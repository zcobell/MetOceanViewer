// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_table_model.hpp"

#include <QAbstractListModel>
#include <QByteArray>
#include <QFuture>
#include <QHash>
#include <QList>
#include <QLocale>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QVariant>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_readout.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/app/list_row.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/decimate.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/value_axis.hpp"
#include "mov/view/viewport.hpp"

namespace mov::app {
namespace {

using core::Time;
using SeriesList = std::vector<std::shared_ptr<const view::ShownSeries>>;
using MergeResult = std::expected<core::TimeAxis, fetch::Thrown>;

/// The times in `window` at which any of the series has a sample, on the
/// global pool. A pool head: never cancelled, its result dropped instead
/// (docs/chart-design.md §5.8).
[[nodiscard]] QFuture<MergeResult> merge_on_pool(SeriesList series,
                                                 core::TimeRange window) {
  return providers::run_guarded(
      *QThreadPool::globalInstance(),
      [series = std::move(series), window]() -> MergeResult {
        return core::merged_times(core::to_vector(
            series |
            std::views::transform(
                [window](const std::shared_ptr<const view::ShownSeries>& s) {
                  const std::span<const Time> times = s->series().times();
                  const auto [lo, hi] = core::index_window(times, window);
                  return times.subspan(lo, hi - lo);
                })));
      },
      [](fetch::Thrown thrown) noexcept -> MergeResult {
        return std::unexpected{thrown};
      });
}

/// What a series has at `at`: a sample of just that time, or none.
struct Cell {
  ReadoutState state = ReadoutState::none;
  std::optional<double> value;
};
[[nodiscard]] Cell cell_at(const view::ShownSeries& series, Time at, Time now) {
  const std::span<const Time> times = series.series().times();
  const auto found = std::ranges::lower_bound(times, at);
  if (found == times.end() or *found != at) {
    return {.state = ReadoutState::no_sample, .value = std::nullopt};
  }
  const core::Sample sample =
      series.series()
          .samples()[static_cast<std::size_t>(found - times.begin())];
  return {.state = sample_state(sample, at, series.role(), now),
          .value = sample.value()};
}

}  // namespace

ChartTableModel::ChartTableModel(QObject* parent)
    : QAbstractListModel{parent} {}

ChartTableModel::~ChartTableModel() = default;

void ChartTableModel::setChart(Chart* chart) {
  if (chart == chart_) {
    return;
  }
  if (chart_) {
    disconnect(chart_, nullptr, this, nullptr);
  }
  drop_rows();
  chart_ = chart;
  if (chart_) {
    connect(chart_, &Chart::contentAboutToChange, this,
            &ChartTableModel::drop_rows);
    connect(chart_, &Chart::contentChanged, this, &ChartTableModel::merge);
    connect(chart_, &Chart::visibilityChanged, this, &ChartTableModel::merge);
    connect(chart_, &Chart::viewportChanged, this, &ChartTableModel::merge);
    // What was not observed yet may be missing now.
    connect(chart_, &Chart::nowChanged, this,
            [this] { say_rows_changed({CellsRole, SpokenRole}); });
    // chart_ is null by then.
    connect(chart_, &QObject::destroyed, this, [this] {
      drop_rows();
      Q_EMIT chartChanged();
    });
  }
  merge();
  Q_EMIT chartChanged();
}

int ChartTableModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(table_.times.size());
}

QVariant ChartTableModel::data(const QModelIndex& index, int role) const {
  // Without its chart it has no rows, but for the moment until it hears so.
  const Chart* const chart = chart_;
  if (chart == nullptr or not is_row_of(*this, index)) {
    return {};
  }
  const Time at = table_.times[static_cast<std::size_t>(index.row())];
  switch (role) {
    case TimeRole:
      return time_text(*chart, at);
    case CellsRole:
      return QVariant::fromValue(cells(*chart, at));
    case SpokenRole:
      return spoken(*chart, at);
    default:
      return {};
  }
}

QHash<int, QByteArray> ChartTableModel::roleNames() const {
  return {{TimeRole, "timeText"}, {CellsRole, "cells"}, {SpokenRole, "spoken"}};
}

void ChartTableModel::merge() {
  const std::uint64_t key = ++merge_key_;
  const Chart* const chart = chart_;
  if (chart == nullptr) {
    show({}, false);
    return;
  }
  const std::optional<view::Viewport>& viewport = chart->viewport();
  if (not viewport) {
    show({}, true);
    return;
  }
  if (merging_) {
    return;
  }
  merging_ = true;
  Table next = table_over(*chart, viewport->window());
  const ChartContent& content = chart->content();
  merge_on_pool(core::to_vector(next.columns |
                                std::views::transform([&](const Column& c) {
                                  return content.series()[c.series].series;
                                })),
                viewport->window())
      .then(this, [this, key,
                   next = std::move(next)](QFuture<MergeResult> f) mutable {
        MergeResult times = providers::take_finished(f);
        merging_ = false;
        if (key != merge_key_) {  // asked for again since
          if (chart_) {
            merge();
          }
        } else if (times) {  // else no memory: the table stays as it is
          next.times = *std::move(times);
          show(std::move(next), true);
        }
      });
}

void ChartTableModel::drop_rows() {
  ++merge_key_;
  show({}, false);
}

ChartTableModel::Table ChartTableModel::table_over(const Chart& chart,
                                                   core::TimeRange window) {
  const ChartContent& content = chart.content();
  Table out{.columns = {},
            .heads = {},
            .times = {},
            .names_year = chart_words::year_for(window, content.zone()) ==
                          chart_words::Year::named};
  for (std::size_t i = 0; i < content.series().size(); ++i) {
    if (chart.visibility()[i]) {
      const ChartSeries& s = content.series()[i];
      const auto range = view::visible_range(s.series->plot(), window);
      out.columns.push_back(
          {.series = i,
           .notation = range ? chart_words::notation_over(*range)
                             : view::LabelNotation{
                                   view::FixedNotation{.decimals = 0}}});
      out.heads.push_back(
          {.label = s.label,
           .unit = QString::fromStdString(
               view::unit_line(s.series->series().meta())),
           .swatch = swatch_of(s.color),
           .letter = letter_of(s.color),
           .predicted = s.series->role() == view::SeriesRole::predicted});
    }
  }
  // The values of one unit line up, as in the readout.
  const auto unit = [&](const Column& c) {
    return content.series()[c.series].series->series().meta().unit();
  };
  const std::vector<Column> own = out.columns;
  for (Column& column : out.columns) {
    for (const Column& other : own) {
      if (unit(other) == unit(column)) {
        column.notation = view::refined(column.notation, other.notation);
      }
    }
  }
  return out;
}

void ChartTableModel::show(Table next, bool ready) {
  // The same times keep their rows, and the view its place in them.
  const bool same_rows = next.times == table_.times;
  const bool columns_changed = next.heads != table_.heads;
  if (not same_rows) {
    beginResetModel();
  }
  table_ = std::move(next);
  if (not same_rows) {
    endResetModel();
  }
  if (columns_changed) {
    Q_EMIT columnsChanged();
  }
  if (same_rows) {
    say_rows_changed({TimeRole, CellsRole, SpokenRole});
  }
  if (std::exchange(ready_, ready) != ready) {
    Q_EMIT readyChanged();
  }
}

void ChartTableModel::say_rows_changed(const QList<int>& roles) {
  if (not table_.times.empty()) {
    Q_EMIT dataChanged(index(0), index(rowCount({}) - 1), roles);
  }
}

QList<ChartTableCell> ChartTableModel::cells(const Chart& chart,
                                             Time at) const {
  const QLocale locale;
  QList<ChartTableCell> out;
  for (const Column& c : table_.columns) {
    const Cell cell =
        cell_at(*chart.content().series()[c.series].series, at, chart.now());
    out.push_back(
        {.text = chart_words::reading(
             cell.state,
             cell.value ? chart_words::number(locale, *cell.value, c.notation)
                        : QString{}),
         .state = ReadoutListModel::state_of(cell.state)});
  }
  return out;
}

QString ChartTableModel::time_text(const Chart& chart, Time at) const {
  return chart_words::moment(QLocale{}, at, chart.content().zone(),
                             table_.names_year ? chart_words::Year::named
                                               : chart_words::Year::left_out);
}

QString ChartTableModel::spoken(const Chart& chart, Time at) const {
  const QLocale locale;
  QStringList read;
  for (const Column& c : table_.columns) {
    const ChartSeries& s = chart.content().series()[c.series];
    const Cell cell = cell_at(*s.series, at, chart.now());
    read << chart_words::spoken(
        s.label, cell.state,
        cell.value ? chart_words::quantity(locale, *cell.value, c.notation,
                                           s.series->series().meta().unit())
                   : QString{});
  }
  return QStringLiteral("%1: %2").arg(time_text(chart, at),
                                      read.join(QStringLiteral(", ")));
}

}  // namespace mov::app
