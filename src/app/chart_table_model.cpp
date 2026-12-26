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
#include <QThreadPool>
#include <QVariant>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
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
#include "mov/app/to_list.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/plot_series.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/value_axis.hpp"
#include "mov/view/viewport.hpp"
#include "mov/view/zone_offsets.hpp"

namespace mov::app {
namespace {

using core::Time;
using SeriesList = std::vector<std::shared_ptr<const view::ShownSeries>>;
using MergeResult = std::expected<core::TimeAxis, fetch::Thrown>;

/// The times in `window` at which any of the series has a sample, on the
/// global pool. A pool head: never cancelled, its result dropped instead
/// (docs/chart-design.md §4).
[[nodiscard]] QFuture<MergeResult> merge_on_pool(
    ChartTableModel::Merge merge_times, SeriesList series,
    core::TimeRange window) {
  return providers::run_guarded(
      *QThreadPool::globalInstance(),
      [merge_times, series = std::move(series), window]() -> MergeResult {
        core::TimeAxis merged = merge_times(core::to_vector(
            series |
            std::views::transform(
                [window](const std::shared_ptr<const view::ShownSeries>& s) {
                  const std::span<const Time> times = s->series().times();
                  const auto [lo, hi] = core::index_window(times, window);
                  return times.subspan(lo, hi - lo);
                })));
        // Room for no time in common was made; the table is kept.
        merged.shrink_to_fit();
        return merged;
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
  const auto found =
      view::nearest_time(series.series().times(), at, Time::duration::zero());
  if (not found) {
    return {.state = ReadoutState::no_sample, .value = std::nullopt};
  }
  const core::Sample sample = series.series().samples()[*found];
  return {.state = sample_state(sample, at, series.role(), now),
          .value = sample.value()};
}

}  // namespace

ChartTableModel::ChartTableModel(QObject* parent)
    : ChartTableModel{&core::merged_times, parent} {}

ChartTableModel::ChartTableModel(Merge merge_times, QObject* parent)
    : QAbstractListModel{parent}, merge_times_{merge_times} {}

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
    connect(chart_, &Chart::visibilityChanged, this, [this] {
      ++series_key_;
      merge();
    });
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

double ChartTableModel::timeAt(int row) const {
  return row >= 0 and row < rowCount({})
             ? static_cast<double>(table_.times[static_cast<std::size_t>(row)]
                                       .time_since_epoch()
                                       .count())
             : std::numeric_limits<double>::quiet_NaN();
}

int ChartTableModel::rowFrom(double at) const {
  if (table_.times.empty() or std::isnan(at)) {
    return table_.times.empty() ? -1 : 0;
  }
  const auto found =
      std::ranges::lower_bound(table_.times, at, {}, [](Time time) {
        return static_cast<double>(time.time_since_epoch().count());
      });
  return std::min(static_cast<int>(found - table_.times.begin()),
                  rowCount({}) - 1);
}

void ChartTableModel::merge() {
  if (merging_) {
    again_ = true;
    return;
  }
  const Chart* const chart = chart_;
  if (chart == nullptr) {
    show({}, {});
    return;
  }
  const std::optional<view::Viewport>& viewport = chart->viewport();
  if (not viewport) {
    show({}, chart_words::no_values_here());
    return;
  }
  merging_ = true;
  Table next = table_of(*chart);
  const ChartContent& content = chart->content();
  merge_on_pool(merge_times_,
                core::to_vector(next.columns |
                                std::views::transform([&](const Column& c) {
                                  return content.series()[c.series].series;
                                })),
                viewport->window())
      .then(this, [this, key = series_key_,
                   next = std::move(next)](QFuture<MergeResult> f) mutable {
        merging_ = false;
        MergeResult times = providers::take_finished(f);
        // Of other series its columns are not the chart's any more. Of another
        // window it is newer than what the table has.
        if (key == series_key_) {
          show_merged(std::move(next), std::move(times));
        }
        if (std::exchange(again_, false)) {
          merge();
        }
      });
}

void ChartTableModel::show_merged(Table next, MergeResult times) {
  if (not times) {
    qWarning("chart table: merging the times failed (%s)",
             times.error() == fetch::Thrown::out_of_memory ? "out of memory"
                                                           : "a bug");
    show(std::move(next), chart_words::no_table());
    return;
  }
  next.times = *std::move(times);
  const QString empty_text = next.columns.empty()
                                 ? chart_words::every_series_hidden()
                                 : chart_words::no_values_here();
  show(std::move(next), empty_text);
}

void ChartTableModel::drop_rows() {
  ++series_key_;
  show({}, {});
}

ChartTableModel::Table ChartTableModel::table_of(const Chart& chart) {
  const ChartContent& content = chart.content();
  Table out;
  for (std::size_t i = 0; i < content.series().size(); ++i) {
    if (chart.visibility()[i]) {
      const ChartSeries& s = content.series()[i];
      out.columns.push_back({.series = i, .notation = s.series->notation()});
      out.heads.push_back(
          {.label = s.label,
           .unit = QString::fromStdString(
               view::unit_line(s.series->series().meta())),
           .swatch = swatch_of(s.color),
           .letter = letter_of(s.color),
           .predicted = s.series->role() == view::SeriesRole::predicted});
    }
  }
  return out;
}

void ChartTableModel::show(Table next, const QString& empty_text) {
  const bool same_times = next.times == table_.times;
  const bool columns_changed = next.heads != table_.heads;
  if (not same_times) {
    Q_EMIT timesAboutToChange();
  }
  replace_table(std::move(next));
  if (columns_changed) {
    Q_EMIT columnsChanged();
  }
  say_rows_changed({TimeRole, CellsRole, SpokenRole});
  const QString text = table_.times.empty() ? empty_text : QString{};
  if (std::exchange(empty_text_, text) != text) {
    Q_EMIT emptyTextChanged();
  }
  if (not same_times) {
    Q_EMIT timesChanged();
  }
}

void ChartTableModel::replace_table(Table next) {
  const int had = rowCount({});
  const int has = static_cast<int>(next.times.size());
  if (has > had) {
    beginInsertRows({}, had, has - 1);
    table_ = std::move(next);
    endInsertRows();
  } else if (has < had) {
    beginRemoveRows({}, has, had - 1);
    table_ = std::move(next);
    endRemoveRows();
  } else {
    table_ = std::move(next);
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
  return to_list(
      table_.columns | std::views::transform([&](const Column& c) {
        const Cell cell = cell_at(*chart.content().series()[c.series].series,
                                  at, chart.now());
        return ChartTableCell{
            .text = chart_words::reading(
                cell.state, cell.value ? chart_words::number(
                                             locale, *cell.value, c.notation)
                                       : QString{}),
            .state = ReadoutListModel::state_of(cell.state)};
      }));
}

QString ChartTableModel::time_text(const Chart& chart, Time at) {
  const view::ZoneOffsets& zone = chart.content().zone();
  const std::optional<view::Viewport>& viewport = chart.viewport();
  // As the crosshair has it (make_readout). Rows come of a window.
  return chart_words::moment(QLocale{}, at, zone,
                             viewport
                                 ? chart_words::year_for(viewport->span(), zone)
                                 : chart_words::Year::named);
}

QString ChartTableModel::spoken(const Chart& chart, Time at) const {
  const QLocale locale;
  const auto spoken_cell = [&](const Column& c) {
    const ChartSeries& s = chart.content().series()[c.series];
    const Cell cell = cell_at(*s.series, at, chart.now());
    return chart_words::spoken(
        s.label, cell.state,
        cell.value ? chart_words::quantity(locale, *cell.value, c.notation,
                                           s.series->series().meta().unit())
                   : QString{});
  };
  return chart_words::spoken_at(
      time_text(chart, at),
      to_list(table_.columns | std::views::transform(spoken_cell)));
}

}  // namespace mov::app
