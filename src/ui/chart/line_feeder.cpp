// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/chart/line_feeder.hpp"

#include <QList>
#include <QObject>
#include <QPointF>
#include <QVariant>
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/ui/chart/line_geometry.hpp"

namespace mov::ui {
namespace {

using Row = app::ChartListModel::Row;

/// What to draw of one frame: the axes, and the series from the lowest to the
/// topmost. It points into the surface's frame.
struct Plot {
  PlotAxes axes;
  std::vector<const app::SeriesLines*> series;
};

/// The observed series last, on top of the others.
[[nodiscard]] Plot plot_of(PlotAxes axes,
                           std::vector<const app::SeriesLines*> series) {
  std::ranges::stable_partition(
      series, [](const app::SeriesLines* s) { return not s->series.observed; });
  return {.axes = axes, .series = std::move(series)};
}

/// The pane in `row`; nullopt when there is none.
[[nodiscard]] std::optional<Plot> pane_plot(const app::ChartSurface& surface,
                                            int row) {
  const std::optional<app::Drawing>& drawing = surface.drawing();
  if (not drawing or row < 0 or row >= std::ssize(drawing->panes)) {
    return std::nullopt;
  }
  const app::PaneDrawing& pane = drawing->panes[static_cast<std::size_t>(row)];
  auto series =
      core::to_vector(pane.series | std::views::transform([&](std::size_t i) {
                        return &drawing->series[i];
                      }));
  const app::ChartWindow& window = surface.window();
  return plot_of({.start_ms = window.start_ms,
                  .end_ms = window.end_ms,
                  .min_value = pane.range.min(),
                  .max_value = pane.range.max()},
                 std::move(series));
}

[[nodiscard]] Plot overview_plot(const app::ChartSurface& surface) {
  const app::Overview& overview = surface.overview_drawing();
  auto series = core::to_vector(
      overview.series |
      std::views::transform([](const app::SeriesLines& s) { return &s; }));
  const app::ChartWindow& window = surface.window();
  return plot_of({.start_ms = window.span_start_ms,
                  .end_ms = window.span_end_ms,
                  .min_value = overview.axis.min_value,
                  .max_value = overview.axis.max_value},
                 std::move(series));
}

/// The part of `lines` that can be seen, as places on the plot.
[[nodiscard]] QList<QList<QPointF>> polylines(
    const PlotAxes& axes, const QList<QList<QPointF>>& lines) {
  QList<QList<QPointF>> visible;
  visible.reserve(lines.size());
  for (const QList<QPointF>& line : lines) {
    if (QList<QPointF> places = visible_part(axes, line); places.size() >= 2) {
      visible.push_back(std::move(places));
    }
  }
  return visible;
}

/// A row for each marker in the window: view::decimate also gives those
/// up to a column past it.
void add_markers(std::vector<Row>& rows, const PlotAxes& axes,
                 const app::SeriesLines& drawn) {
  for (const QPointF& sample : drawn.markers) {
    const QPointF at = place(axes, sample);
    if (at.x() >= 0.0 and at.x() <= 1.0) {
      rows.push_back(
          {.key = 0,
           .cells = {at.x(), at.y(), QVariant::fromValue(drawn.series.color),
                     drawn.series.debut}});
    }
  }
}

/// The model's new rows. The two models take theirs one after the other: a slot
/// on the lines' signals can still read the old markers. Nothing reads the two
/// together.
void show(app::ChartListModel& model, std::vector<Row> rows) {
  model.stage(std::move(rows));
  model.commit();
  model.announce();
}

}  // namespace

LineListModel::LineListModel(QObject* parent)
    : ChartListModel{
          {"polylines", "seriesColor", "observed", "dashed", "debut"},
          parent} {}
LineListModel::~LineListModel() = default;

LineMarkerListModel::LineMarkerListModel(QObject* parent)
    : ChartListModel{{"across", "up", "seriesColor", "debut"}, parent} {}
LineMarkerListModel::~LineMarkerListModel() = default;

LineFeeder::LineFeeder(QObject* parent) : QObject{parent} {}
LineFeeder::~LineFeeder() = default;

void LineFeeder::setSurface(app::ChartSurface* surface) {
  if (surface == surface_) {
    return;
  }
  if (surface_) {
    disconnect(surface_, nullptr, this, nullptr);
  }
  surface_ = surface;
  if (surface_) {
    // One signal per kind of pane, so a pan does not read the overview.
    connect(surface_, &app::ChartSurface::drawingChanged, this, [this] {
      if (not overview_) {
        feed();
      }
    });
    connect(surface_, &app::ChartSurface::overviewChanged, this, [this] {
      if (overview_) {
        feed();
      }
    });
    // surface_ is null by then.
    connect(surface_, &QObject::destroyed, this, [this] {
      feed();
      Q_EMIT surfaceChanged();
    });
  }
  feed();
  Q_EMIT surfaceChanged();
}

void LineFeeder::setPane(int pane) {
  if (std::exchange(pane_, pane) != pane) {
    feed();
    Q_EMIT paneChanged();
  }
}

void LineFeeder::setOverview(bool overview) {
  if (std::exchange(overview_, overview) != overview) {
    feed();
    Q_EMIT overviewChanged();
  }
}

void LineFeeder::componentComplete() {
  complete_ = true;
  feed();
}

void LineFeeder::feed() {
  if (not complete_) {
    return;
  }
  std::vector<Row> lines;
  std::vector<Row> markers;
  int count = 0;
  if (const app::ChartSurface* const surface = surface_) {
    ++frames_;
    const std::optional<Plot> plot =
        overview_ ? overview_plot(*surface) : pane_plot(*surface, pane_);
    if (plot) {
      for (const app::SeriesLines* const drawn : plot->series) {
        const app::PaneSeries& s = drawn->series;
        const QList<QList<QPointF>> seen = polylines(plot->axes, drawn->lines);
        if (not seen.isEmpty()) {
          count += static_cast<int>(seen.size());
          lines.push_back({.key = static_cast<std::size_t>(s.index),
                           .cells = {QVariant::fromValue(seen),
                                     QVariant::fromValue(s.color), s.observed,
                                     drawn->dashed, s.debut}});
        }
        add_markers(markers, plot->axes, *drawn);
      }
    }
  }
  show(lines_, std::move(lines));
  show(markers_, std::move(markers));
  if (std::exchange(line_count_, count) != count) {
    Q_EMIT lineCountChanged();
  }
}

}  // namespace mov::ui
