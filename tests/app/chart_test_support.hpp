// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Helpers of the chart's tests: contents built by hand, a view of a list
// model that knows only its signals, and a watch for half-published frames.

#pragma once

#include <QAbstractItemModel>
#include <QHash>
#include <QList>
#include <QLocale>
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
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_panes.hpp"
#include "mov/app/chart_readout.hpp"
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
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
#include "mov/test/time_range_strings.hpp"
#include "mov/view/chart_span.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/viewport.hpp"

namespace mov::test::chart {

using namespace std::chrono_literals;
// mov::test::app hides it where a test includes that namespace's helpers too.
namespace app = mov::app;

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
  core::QuantityId quantity = core::Quantity::water_level;
  core::Time begin = t0;
  core::Time::duration step = 6min;
  std::size_t count = 721;  // three days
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
    const QTimeZone& zone = chicago()) {
  const std::optional<core::TimeRange> span = view::chart_span(
      requested, series | std::views::transform(
                              [](const app::ChartSeries& s) -> const auto& {
                                return *s.series;
                              }));
  auto made = app::ChartContent::make(
      {.series = std::move(series),
       .zone = span ? app::zone_offsets(zone, *span) : view::ZoneOffsets::utc(),
       .span = span});
  REQUIRE(made.has_value());
  return *std::move(made);
}

/// The gauge's series in gauge_specs() and in content made from it.
namespace gauge {
inline constexpr int observed = 0;
inline constexpr int predicted = 1;
inline constexpr int residual = 2;
}  // namespace gauge

/// The values `v`, a sample each; NaN is Missing.
[[nodiscard]] inline SampleAt values(std::vector<double> v) {
  return [v = std::move(v)](std::size_t i) {
    return core::finite_or_missing(v.at(i));
  };
}
inline constexpr double missing = std::numeric_limits<double>::quiet_NaN();
[[nodiscard]] inline SampleAt all_missing() {
  return [](std::size_t) { return core::Sample{core::Missing{}}; };
}

/// Hourly predictions of a tide of 12.42 hours, whose dashes are seen in a plot
/// of 440 px while its window is no longer than 364 hours (view::dashes_show).
[[nodiscard]] inline SeriesSpec hourly_tide(std::size_t days) {
  return {.role = view::SeriesRole::predicted,
          .quantity = core::Quantity::water_level_prediction,
          .step = 60min,
          .count = days * 24,
          .sample = [](std::size_t i) {
            return core::finite_or_missing(std::sin(
                static_cast<double>(i) * 2.0 * std::numbers::pi / 12.42));
          }};
}

/// The specs of a gauge's three days (gauge::observed and so on), the
/// residual hidden at first. A sawtooth: 125 samples, 12.5 hours, up from
/// 0.05 m to 0.546 m, the prediction from 0 m to 0.3968 m.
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
  return content_of(
      core::to_vector(specs | std::views::transform([&](const SeriesSpec& s) {
                        return chart_series(s, station(owner));
                      })),
      requested);
}

/// Shows `next` on `chart` as its feeds do for the same station in other units
/// or over a grown span: the window stays, and each series that was there is as
/// visible as it was.
inline void show_next(app::Chart& chart, app::ChartContent next) {
  app::ChartState left = mov::test::must(chart.state());
  left.visible = app::kept_visibility(next.series(), chart.content().series(),
                                      left.visible);
  chart.set_content(std::move(next), app::Restore{.state = std::move(left)});
}

/// Details' panel: 440 px wide, room for three panes and every label, and no
/// overview.
[[nodiscard]] inline app::SurfaceGeometry panel_geometry() {
  return {.width_px = 440.0,
          .device_pixel_ratio = 1.0,
          .pane_heights_px = {140.0, 96.0, 96.0},
          .time_labels = {.time_px = 60.0, .day_px = 60.0, .month_px = 60.0},
          .min_value_spacing_px = 24.0,
          .zoom_pill_px = 34.0,
          .now_label_px = 16.0};
}

/// The same with an overview.
[[nodiscard]] inline app::SurfaceGeometry expanded_geometry() {
  auto geometry = panel_geometry();
  geometry.overview_width_px = 400.0;
  return geometry;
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
    connect(model_, &QAbstractItemModel::modelAboutToBeReset, this,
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

/// The same size for make_drawing, nothing kept free.
[[nodiscard]] inline app::DrawingSize panel_size() {
  return {.width_px = 440.0,
          .device_pixel_ratio = 1.0,
          .pane_heights_px = {140.0, 96.0, 96.0},
          .time_labels = {.time_px = 60.0, .day_px = 60.0, .month_px = 60.0},
          .min_value_spacing_px = 24.0,
          .free_top_px = 0.0,
          .min_dashed_swing_px = view::min_dashed_swing_px};
}

[[nodiscard]] inline QLocale english() {
  return QLocale{QLocale::English, QLocale::UnitedStates};
}

/// What the pure functions take beside a content, to be changed by a test.
struct Scene {
  explicit Scene(app::ChartContent shown_content)
      : content{std::move(shown_content)},
        visible(content.series().size()),
        viewport{view::Viewport::make(mov::test::must(content.span()),
                                      content.smallest_step())} {
    std::ranges::transform(content.series(), visible.begin(),
                           &app::ChartSeries::starts_visible);
  }

  [[nodiscard]] app::PaneChoice panes() const {
    return {.content = content,
            .visible = visible,
            .layout = layout,
            .max_panes = max_panes};
  }
  [[nodiscard]] app::Drawing draw(
      const app::Drawing* previous = nullptr) const {
    return app::make_drawing({.panes = panes(),
                              .viewport = viewport,
                              .size = size,
                              .now = now,
                              .previous = previous,
                              .locale = english()});
  }
  [[nodiscard]] app::Readout read(const view::Cursor& cursor) const {
    const app::Drawing drawing = draw();
    return app::make_readout(content, visible, &drawing, cursor, now,
                             english());
  }
  /// With the keyboard's crosshair at `at`.
  [[nodiscard]] app::Readout read_at(core::Time at) const {
    return read(view::KeyedAt{.at = at});
  }
  void show(core::TimeRange window) {
    // As wide as the window, then moved to it.
    const auto width = [](core::TimeRange r) {
      return static_cast<double>((r.end() - r.begin()).count());
    };
    viewport = viewport.reset().zoomed(viewport.span().begin(),
                                       width(window) / width(viewport.span()));
    viewport = viewport.panned(window.begin() - viewport.window().begin());
    REQUIRE(viewport.window().begin() == window.begin());
  }

  app::ChartContent content;
  std::vector<bool> visible;
  /// Of the whole span at first.
  view::Viewport viewport;
  app::PaneLayout layout = app::PaneLayout::overlay;
  std::optional<std::size_t> max_panes = std::nullopt;
  app::DrawingSize size = panel_size();
  /// After every sample.
  core::Time now = t0 + 9000h;
};

[[nodiscard]] inline QStringList readings(const app::Readout& readout) {
  QStringList out;
  for (const app::ReadoutRow& row : readout.rows) {
    out << row.text;
  }
  return out;
}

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
  const app::ChartWindow& w = s.window();
  out << number(w.start_ms) << number(w.end_ms) << number(w.span_start_ms)
      << number(w.span_end_ms) << QString::number(int{w.at_full_span}) << w.text
      << w.full_text << s.zoneText() << s.omittedPanes();
  const app::ChartCursor& c = s.cursor();
  out << QStringLiteral("cursor %1 %2").arg(c.shown).arg(c.keyed) << number(c.x)
      << c.time_text << c.description;
  out << QStringLiteral("overview") << number(s.overview().min_value)
      << number(s.overview().max_value);
  out << s.tickSamples().times << s.tickSamples().days
      << s.tickSamples().months;
  out << QStringLiteral("now %1 %2").arg(s.now().shown).arg(number(s.now().x));
  add_model(*s.ticks());
  add_model(*s.panes(), {app::PaneListModel::ValueTicksRole});
  add_model(*s.readout());
  for (int row = 0; row < s.panes()->rowCount({}); ++row) {
    const QModelIndex pane = s.panes()->index(row);
    add_model(*s.panes()
                   ->data(pane, app::PaneListModel::ValueTicksRole)
                   .value<app::ValueTickListModel*>());
  }
  const auto add_points = [&](const QList<QPointF>& points) {
    out << QString::number(points.size());
    for (const QPointF& p : points) {
      out << number(p.x()) << number(p.y());
    }
  };
  for (int series = 0; series < s.readout()->rowCount({}); ++series) {
    for (const auto& lines : {s.lines(series), s.overview_lines(series)}) {
      out << QStringLiteral("%1 lines").arg(lines.size());
      std::ranges::for_each(lines, add_points);
    }
    add_points(s.markers(series));
    add_points(s.overview_markers(series));
  }
  return out.join(QLatin1Char('\n'));
}

/// Reads the whole frame in a slot of every signal of a surface and its
/// models. After a turn, only_whole_frames() says whether each signal that
/// something is about to change saw the frame before the turn, and every other
/// one the frame after it.
class FrameWatch : public QObject {
 public:
  explicit FrameWatch(app::ChartSurface& surface)
      : surface_{&surface}, before_{frame_text(surface)} {
    using Surface = app::ChartSurface;
    const auto look = [this] { new_.push_back(frame_text(*surface_)); };
    for (const auto signal :
         {&Surface::drawingChanged, &Surface::overviewChanged,
          &Surface::cursorChanged, &Surface::nowChanged,
          &Surface::tickSamplesChanged}) {
      connect(surface_, signal, this, look);
    }
    for (QAbstractItemModel* m : std::initializer_list<QAbstractItemModel*>{
             surface_->ticks(), surface_->panes(), surface_->readout()}) {
      watch(*m);
    }
    for (int row = 0; row < surface_->panes()->rowCount({}); ++row) {
      watch(*surface_->panes()
                 ->data(surface_->panes()->index(row),
                        app::PaneListModel::ValueTicksRole)
                 .value<app::ValueTickListModel*>());
    }
  }

  [[nodiscard]] std::size_t looks() const { return old_.size() + new_.size(); }
  [[nodiscard]] bool only_whole_frames() const {
    const QString after = frame_text(*surface_);
    const auto all = [](const std::vector<QString>& seen, const QString& one) {
      return std::ranges::all_of(
          seen, [&one](const QString& text) { return text == one; });
    };
    return all(old_, before_) and all(new_, after);
  }

 private:
  void watch(const QAbstractItemModel& m) {
    using Model = QAbstractItemModel;
    const auto look_before = [this] { old_.push_back(frame_text(*surface_)); };
    const auto look = [this] { new_.push_back(frame_text(*surface_)); };
    connect(&m, &Model::rowsAboutToBeInserted, this, look_before);
    connect(&m, &Model::rowsAboutToBeRemoved, this, look_before);
    connect(&m, &Model::rowsInserted, this, look);
    connect(&m, &Model::rowsRemoved, this, look);
    connect(&m, &Model::dataChanged, this, look);
  }

  app::ChartSurface* surface_;
  QString before_;
  std::vector<QString> old_;
  std::vector<QString> new_;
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
