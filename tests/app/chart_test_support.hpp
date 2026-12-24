// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Helpers of the chart's tests: contents built by hand, a view of a list
// model that knows only its signals, and a watch for half-published frames.

#pragma once

#include <QAbstractItemModel>
#include <QHash>
#include <QList>
#include <QMetaMethod>
#include <QModelIndex>
#include <QObject>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/app/zone_offsets.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

// TimeRange has begin() and end(), so Catch2 mistakes it for a range of
// iterators (as in tests/fetch/catch_strings.hpp).
template <>
struct Catch::StringMaker<mov::core::TimeRange> {
  static std::string convert(const mov::core::TimeRange& range) {
    return "[" + std::to_string(range.begin().time_since_epoch().count()) +
           ", " + std::to_string(range.end().time_since_epoch().count()) +
           ") ms";
  }
};

namespace mov::test::chart {

using namespace std::chrono_literals;

/// Midnight of Saturday 19 December 2026 in Chicago (CST, UTC-6).
inline constexpr core::Time t0{
    std::chrono::sys_days{std::chrono::year{2026} / 12 / 19} + 6h};

[[nodiscard]] inline core::TimeRange range(core::Time begin, core::Time end) {
  const auto made = core::TimeRange::make(begin, end);
  REQUIRE(made.has_value());
  return *made;
}

[[nodiscard]] inline view::StationRef station(const std::string& id) {
  const auto made = core::StationId<core::provider::Coops>::make(id);
  REQUIRE(made.has_value());
  return view::CatalogRef<core::provider::Coops>{.id = *made};
}

/// What a hand-built series holds at sample i.
using SampleAt = std::function<core::Sample(std::size_t)>;

/// A series to build: `count` samples `step` apart from `begin`.
struct SeriesSpec {
  view::SeriesRole role = view::SeriesRole::observed;
  core::Quantity quantity = core::Quantity::water_level;
  core::Time begin = t0;
  core::Time::duration step = 6min;
  std::size_t count = 720;  // three days
  SampleAt sample = [](std::size_t i) {
    return core::finite_or_missing(static_cast<double>(i % 100) / 100.0);
  };
  std::optional<core::VerticalDatum> datum = std::nullopt;
  std::size_t other_index = 0;
  std::string label{};
  core::Unit unit = core::LengthUnit::meter;
};

[[nodiscard]] inline std::shared_ptr<const view::ShownSeries> shown(
    const SeriesSpec& spec) {
  core::TimeAxis times;
  std::vector<core::Sample> samples;
  for (std::size_t i = 0; i < spec.count; ++i) {
    times.push_back(spec.begin + (spec.step * static_cast<std::int64_t>(i)));
    samples.push_back(spec.sample(i));
  }
  auto meta = core::SeriesMeta::make(
      {.quantity = spec.quantity, .label = spec.label, .unit = spec.unit});
  if (spec.datum) {
    auto with_datum = meta.assume_datum(*spec.datum);
    REQUIRE(with_datum.has_value());
    meta = *std::move(with_datum);
  }
  auto made = core::TimeSeries::make(std::move(times), std::move(samples),
                                     std::move(meta));
  REQUIRE(made.has_value());
  return std::make_shared<const view::ShownSeries>(
      view::ShownSeries::make(*std::move(made), spec.role, spec.other_index));
}

[[nodiscard]] inline app::ChartSeries chart_series(
    const SeriesSpec& spec, const view::StationRef& owner) {
  auto series = shown(spec);
  const view::SeriesColor color = series->color();
  const bool visible = series->visible();
  auto label = QString::fromStdString(view::series_label(*series));
  return {.series = std::move(series),
          .owner = owner,
          .color = color,
          .label = std::move(label),
          .starts_visible = visible};
}

[[nodiscard]] inline QTimeZone chicago() {
  const QTimeZone zone{QByteArrayLiteral("America/Chicago")};
  REQUIRE(zone.isValid());
  return zone;
}

[[nodiscard]] inline app::ChartContent content_of(
    std::vector<app::ChartSeries> series,
    std::optional<core::TimeRange> requested = std::nullopt,
    app::PaneLayout layout = app::PaneLayout::overlay,
    const QTimeZone& zone = chicago()) {
  std::optional<core::TimeRange> span = requested;
  for (const app::ChartSeries& s : series) {
    if (not s.series->series().empty()) {
      const auto times = s.series->series().times();
      const auto own = range(times.front(), times.back() + 1ms);
      span = span ? range(std::min(span->begin(), own.begin()),
                          std::max(span->end(), own.end()))
                  : own;
    }
  }
  auto made = app::ChartContent::make(
      {.series = std::move(series),
       .zone = span ? app::zone_offsets(zone, *span) : view::ZoneOffsets::utc(),
       .requested = requested,
       .layout = layout});
  REQUIRE(made.has_value());
  return *std::move(made);
}

/// The specs of a gauge's three days: observed, predicted and residual.
[[nodiscard]] inline std::vector<SeriesSpec> gauge_specs() {
  const auto wave = [](double size, double lift) {
    return [size, lift](std::size_t i) {
      return core::finite_or_missing(
          (size * static_cast<double>(i % 125) / 125.0) + lift);
    };
  };
  return {{.role = view::SeriesRole::observed,
           .quantity = core::Quantity::water_level,
           .sample = wave(0.5, 0.05),
           .datum = core::VerticalDatum::mllw},
          {.role = view::SeriesRole::predicted,
           .quantity = core::Quantity::water_level_prediction,
           .sample = wave(0.4, 0.0),
           .datum = core::VerticalDatum::mllw},
          {.role = view::SeriesRole::residual,
           .quantity = core::Quantity::difference,
           .sample = wave(0.1, 0.05)}};
}

[[nodiscard]] inline app::ChartContent content_from(
    const std::vector<SeriesSpec>& specs,
    std::optional<core::TimeRange> requested = std::nullopt,
    const std::string& owner = "8729840") {
  std::vector<app::ChartSeries> series;
  for (const SeriesSpec& spec : specs) {
    series.push_back(chart_series(spec, station(owner)));
  }
  return content_of(std::move(series), requested);
}

/// Details' panel: 440 px wide, two panes, room for every label.
[[nodiscard]] inline app::SurfaceGeometry panel_geometry() {
  return {.width_px = 440.0,
          .device_pixel_ratio = 1.0,
          .pane_heights_px = {140.0, 96.0, 96.0},
          .min_tick_spacing_px = 60.0,
          .min_value_spacing_px = 28.0,
          .zoom_pill_px = 34.0,
          .now_label_px = 16.0};
}

/// A view of a model that knows only what its signals say, as a QML
/// Repeater does: it REQUIREs that they are consistent, and matches() says
/// whether following them gave the model's rows.
class ModelMirror : public QObject {
 public:
  explicit ModelMirror(const QAbstractItemModel& model)
      : model_{&model}, rows_{read_all()} {
    const auto whole_old_model = [this] { check_old(); };
    connect(model_, &QAbstractItemModel::rowsAboutToBeInserted, this,
            whole_old_model);
    connect(model_, &QAbstractItemModel::rowsAboutToBeRemoved, this,
            whole_old_model);
    connect(model_, &QAbstractItemModel::rowsInserted, this,
            [this](const QModelIndex&, int first, int last) {
              for (int row = first; row <= last; ++row) {
                rows_.insert(row, read(row));
              }
              inserted += last - first + 1;
            });
    connect(model_, &QAbstractItemModel::rowsRemoved, this,
            [this](const QModelIndex&, int first, int last) {
              REQUIRE(last < rows_.size());
              rows_.remove(first, last - first + 1);
              removed += last - first + 1;
            });
    connect(model_, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex& from, const QModelIndex& to,
                   const QList<int>& roles) {
              REQUIRE(to.row() < rows_.size());
              for (int row = from.row(); row <= to.row(); ++row) {
                for (const int role : roles) {
                  const QVariant now =
                      model_->data(model_->index(row, 0), role);
                  CHECK(rows_[row].value(role) != now);  // else no change
                  rows_[row][role] = now;
                  ++cells;
                }
              }
            });
    connect(model_, &QAbstractItemModel::modelReset, this, [this] {
      rows_ = read_all();
      ++resets;
    });
  }

  [[nodiscard]] bool matches() const { return rows_ == read_all(); }
  void forget() { inserted = removed = cells = resets = 0; }

  int inserted = 0;
  int removed = 0;
  /// Changed cells.
  int cells = 0;
  int resets = 0;

 private:
  using Row = QHash<int, QVariant>;

  [[nodiscard]] Row read(int row) const {
    Row out;
    const auto roles = model_->roleNames();
    for (auto it = roles.keyBegin(); it != roles.keyEnd(); ++it) {
      out[*it] = model_->data(model_->index(row, 0), *it);
    }
    return out;
  }
  [[nodiscard]] QList<Row> read_all() const {
    QList<Row> out;
    for (int row = 0; row < model_->rowCount(); ++row) {
      out.push_back(read(row));
    }
    return out;
  }
  void check_old() const { CHECK(matches()); }

  const QAbstractItemModel* model_;
  QList<Row> rows_;
};

/// Everything QML reads of a surface, as text.
[[nodiscard]] inline QString frame_text(app::ChartSurface& s) {
  QStringList out;
  const auto number = [](double v) { return QString::number(v, 'g', 17); };
  const auto add_model = [&](const QAbstractItemModel& m,
                             const QList<int>& skipped = {}) {
    const auto roles = m.roleNames();
    QList<int> sorted{roles.keyBegin(), roles.keyEnd()};
    std::ranges::sort(sorted);
    for (int row = 0; row < m.rowCount(); ++row) {
      QStringList cells;
      for (const int role : sorted) {
        if (not skipped.contains(role)) {
          const QVariant v = m.data(m.index(row, 0), role);
          cells << (v.typeId() == QMetaType::Double ? number(v.toDouble())
                                                    : v.toString());
        }
      }
      out << cells.join(QLatin1Char('|'));
    }
  };
  out << number(s.window().start_ms) << number(s.window().end_ms)
      << s.window().text << s.zoneText() << s.omittedPanes();
  out << QStringLiteral("cursor %1 %2 %3")
             .arg(s.cursor().shown)
             .arg(number(s.cursor().x), s.cursor().description);
  out << QStringLiteral("now %1 %2").arg(s.now().shown).arg(number(s.now().x));
  add_model(*s.ticks());
  add_model(*s.panes(), {app::PaneListModel::ValueTicksRole,
                         app::PaneListModel::SeriesRole});
  add_model(*s.readout());
  for (int row = 0; row < s.panes()->rowCount({}); ++row) {
    const QModelIndex pane = s.panes()->index(row);
    add_model(*s.panes()
                   ->data(pane, app::PaneListModel::ValueTicksRole)
                   .value<app::ValueTickListModel*>());
    for (const app::PaneSeries& series :
         s.panes()
             ->data(pane, app::PaneListModel::SeriesRole)
             .value<QList<app::PaneSeries>>()) {
      out << QStringLiteral("series %1").arg(series.index);
    }
  }
  for (int series = 0; series < s.readout()->rowCount({}); ++series) {
    const auto lines = s.lines(series);
    out << QStringLiteral("%1 lines").arg(lines.size());
    for (const auto& line : lines) {
      out << number(line.front().x()) << number(line.front().y())
          << number(line.back().x()) << number(line.back().y())
          << QString::number(line.size());
    }
  }
  return out.join(QLatin1Char('\n'));
}

/// Reads the whole frame in a slot of every signal of a surface and its
/// models. After a turn, only_whole_frames() says whether each reading was
/// the frame before the turn or the one after it, never a mix.
class FrameWatch : public QObject {
 public:
  explicit FrameWatch(app::ChartSurface& surface)
      : surface_{&surface}, before_{frame_text(surface)} {
    const auto look = [this] { seen_.push_back(frame_text(*surface_)); };
    connect(surface_, &app::ChartSurface::frameChanged, this, look);
    connect(surface_, &app::ChartSurface::linesChanged, this, look);
    connect(surface_, &app::ChartSurface::cursorChanged, this, look);
    connect(surface_, &app::ChartSurface::overviewChanged, this, look);
    for (QAbstractItemModel* m : std::initializer_list<QAbstractItemModel*>{
             surface_->ticks(), surface_->panes(), surface_->readout()}) {
      watch(*m, look);
    }
    for (int row = 0; row < surface_->panes()->rowCount({}); ++row) {
      watch(*surface_->panes()
                 ->data(surface_->panes()->index(row),
                        app::PaneListModel::ValueTicksRole)
                 .value<app::ValueTickListModel*>(),
            look);
    }
  }

  [[nodiscard]] std::size_t looks() const { return seen_.size(); }
  [[nodiscard]] bool only_whole_frames() const {
    const QString after = frame_text(*surface_);
    return std::ranges::all_of(seen_, [&](const QString& seen) {
      return seen == before_ or seen == after;
    });
  }

 private:
  template <class Look>
  void watch(QAbstractItemModel& m, const Look& look) {
    connect(&m, &QAbstractItemModel::rowsAboutToBeInserted, this, look);
    connect(&m, &QAbstractItemModel::rowsInserted, this, look);
    connect(&m, &QAbstractItemModel::rowsAboutToBeRemoved, this, look);
    connect(&m, &QAbstractItemModel::rowsRemoved, this, look);
    connect(&m, &QAbstractItemModel::dataChanged, this, look);
  }

  app::ChartSurface* surface_;
  QString before_;
  std::vector<QString> seen_;
};

/// Counts a signal's emissions while it lives.
class SignalCount : public QObject {
 public:
  template <class Sender, class Signal>
  SignalCount(const Sender& sender, Signal signal) {
    connect(&sender, signal, this, [this] { ++count; });
  }
  int count = 0;
};

}  // namespace mov::test::chart
