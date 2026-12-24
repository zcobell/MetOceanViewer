// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/chart/line_feeder.hpp"

#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QPointF>
#include <QVariant>
#include <algorithm>
#include <cstddef>
#include <functional>
#include <utility>
#include <vector>

#include "mov/app/chart_models.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/ui/chart/line_geometry.hpp"

namespace mov::ui {
namespace {

using Row = app::ChartListModel::Row;

/// `role` of the pane in `row`.
template <class T>
[[nodiscard]] T pane_value(const app::PaneListModel& panes, int row, int role) {
  return panes.data(panes.index(row), role).template value<T>();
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

/// A row for each of `samples` in the window: view::decimate also gives those
/// up to a column past it.
void add_markers(std::vector<Row>& rows, const PlotAxes& axes,
                 const app::PaneSeries& series, const QList<QPointF>& samples) {
  for (const QPointF& sample : samples) {
    const QPointF at = place(axes, sample);
    if (at.x() >= 0.0 and at.x() <= 1.0) {
      rows.push_back(
          {.key = 0, .cells = {at.x(), at.y(), series.swatch, series.letter}});
    }
  }
}

void show(app::ChartListModel& model, std::vector<Row> rows) {
  model.stage(std::move(rows));
  model.commit();
  model.announce();
}

}  // namespace

LineListModel::LineListModel(QObject* parent)
    : ChartListModel{{"polylines", "swatch", "letter", "observed", "predicted"},
                     parent} {}
LineListModel::~LineListModel() = default;

LineMarkerListModel::LineMarkerListModel(QObject* parent)
    : ChartListModel{{"across", "up", "swatch", "letter"}, parent} {}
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
      if (pane_ != overview_pane) {
        feed();
      }
    });
    connect(surface_, &app::ChartSurface::overviewChanged, this, [this] {
      if (pane_ == overview_pane) {
        feed();
      }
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

void LineFeeder::componentComplete() {
  complete_ = true;
  feed();
}

PlotAxes LineFeeder::axes(app::ChartSurface& surface) const {
  const app::ChartWindow& window = surface.window();
  if (pane_ == overview_pane) {
    const app::OverviewAxis& strip = surface.overview();
    return {.start_ms = window.span_start_ms,
            .end_ms = window.span_end_ms,
            .min_value = strip.min_value,
            .max_value = strip.max_value};
  }
  using Panes = app::PaneListModel;
  const Panes& panes = *surface.panes();
  return {.start_ms = window.start_ms,
          .end_ms = window.end_ms,
          .min_value = pane_value<double>(panes, pane_, Panes::MinValueRole),
          .max_value = pane_value<double>(panes, pane_, Panes::MaxValueRole)};
}

QList<app::PaneSeries> LineFeeder::series(app::ChartSurface& surface) const {
  // The overview's series are the first pane's of the overlay layout, which
  // the stacked one spreads over several: every pane's, then, as the others
  // have no overview lines.
  const bool overview = pane_ == overview_pane;
  const app::PaneListModel& panes = *surface.panes();
  QList<app::PaneSeries> series;
  for (int row = 0; row < panes.rowCount({}); ++row) {
    if (overview or row == pane_) {
      series += pane_value<QList<app::PaneSeries>>(
          panes, row, app::PaneListModel::SeriesRole);
    }
  }
  // The observed series last, on top of the others.
  std::ranges::stable_partition(series, std::logical_not{},
                                &app::PaneSeries::observed);
  return series;
}

void LineFeeder::feed() {
  if (not complete_) {
    return;
  }
  std::vector<Row> lines;
  std::vector<Row> markers;
  int count = 0;
  if (app::ChartSurface* const surface = surface_) {
    ++frames_;
    const bool overview = pane_ == overview_pane;
    const PlotAxes plot = axes(*surface);
    const QList<app::PaneSeries> shown = series(*surface);
    for (const app::PaneSeries& s : shown) {
      const QList<QList<QPointF>> seen =
          polylines(plot, overview ? surface->overview_lines(s.index)
                                   : surface->lines(s.index));
      if (not seen.isEmpty()) {
        count += static_cast<int>(seen.size());
        lines.push_back({.key = static_cast<std::size_t>(s.index),
                         .cells = {QVariant::fromValue(seen), s.swatch,
                                   s.letter, s.observed, s.predicted}});
      }
      add_markers(markers, plot, s,
                  overview ? surface->overviewMarkers(s.index)
                           : surface->markers(s.index));
    }
  }
  show(lines_, std::move(lines));
  show(markers_, std::move(markers));
  if (std::exchange(line_count_, count) != count) {
    Q_EMIT lineCountChanged();
  }
}

}  // namespace mov::ui
