// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/chart/graphs_line_feeder.hpp"

#include <QColor>
#include <QList>
#include <QMetaObject>
#include <QModelIndex>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QVariant>
#include <QtGraphs/QLineSeries>
#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/app/chart_models.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/ui/chart/line_geometry.hpp"

namespace mov::ui {
namespace {

/// `role` of the pane in `row`.
template <class T>
[[nodiscard]] T pane_value(const app::PaneListModel& panes, int row, int role) {
  return panes.data(panes.index(row), role).template value<T>();
}

/// view::decimate also gives the samples up to a column past the window.
[[nodiscard]] bool in_window(QPointF place) noexcept {
  return place.x() >= 0.0 and place.x() <= 1.0;
}

}  // namespace

LineMarkerListModel::LineMarkerListModel(QObject* parent)
    : ChartListModel{{"across", "up", "ink"}, parent} {}
LineMarkerListModel::~LineMarkerListModel() = default;

GraphsLineFeeder::GraphsLineFeeder(QObject* parent) : QObject{parent} {}
GraphsLineFeeder::~GraphsLineFeeder() = default;

// ---- Inputs ----

void GraphsLineFeeder::setSurface(app::ChartSurface* surface) {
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

void GraphsLineFeeder::setPane(int pane) {
  if (std::exchange(pane_, pane) != pane) {
    feed();
    Q_EMIT paneChanged();
  }
}

void GraphsLineFeeder::setView(QQuickItem* view) {
  if (view == view_) {
    return;
  }
  for (const Pooled& pooled : pool_) {
    delete pooled.line;  // which takes itself out of its view
  }
  pool_.clear();
  drawn_ = 0;
  view_ = view;
  feed();
  Q_EMIT viewChanged();
}

void GraphsLineFeeder::setStyle(const LineStyle& style) {
  if (style == style_) {
    return;
  }
  style_ = style;
  if (view_) {
    for (Pooled& pooled : pool_ | std::views::take(drawn_)) {
      ink(pooled);
    }
  }
  show_markers();
  Q_EMIT styleChanged();
}

void GraphsLineFeeder::componentComplete() {
  complete_ = true;
  feed();
}

FeedCosts GraphsLineFeeder::take_costs() noexcept {
  return std::exchange(costs_, {});
}

// ---- The frame ----

PlotAxes GraphsLineFeeder::axes(app::ChartSurface& surface) const {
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

QList<app::PaneSeries> GraphsLineFeeder::series(
    app::ChartSurface& surface) const {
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

GraphsLineFeeder::Frame GraphsLineFeeder::read_frame() const {
  Frame frame;
  app::ChartSurface* const surface = surface_;
  if (surface == nullptr) {
    return frame;
  }
  const bool overview = pane_ == overview_pane;
  const PlotAxes plot = axes(*surface);
  const QList<app::PaneSeries> shown = series(*surface);
  for (const app::PaneSeries& s : shown) {
    const QList<QList<QPointF>> lines =
        overview ? surface->overview_lines(s.index) : surface->lines(s.index);
    for (const QList<QPointF>& line : lines) {
      QList<QPointF> places = visible_part(plot, line);
      if (places.size() >= 2) {
        frame.lines.push_back({.series = s, .places = std::move(places)});
      }
    }
    const QList<QPointF> lone = overview ? surface->overviewMarkers(s.index)
                                         : surface->markers(s.index);
    for (const QPointF& sample : lone) {
      const QPointF at = place(plot, sample);
      if (in_window(at)) {
        frame.markers.push_back({.series = s, .place = at});
      }
    }
  }
  return frame;
}

void GraphsLineFeeder::feed() {
  if (not complete_ or not view_) {
    return;
  }
  ++costs_.frames;
  Frame frame = read_frame();
  show_lines(std::move(frame.lines));
  shown_markers_ = std::move(frame.markers);
  show_markers();
}

// ---- Into Qt Graphs ----

void GraphsLineFeeder::show_lines(std::vector<Line> lines) {
  while (pool_.size() < lines.size()) {
    pool_.push_back(make_line(static_cast<int>(pool_.size())));
  }
  for (std::size_t k = 0; k < lines.size(); ++k) {
    Pooled& pooled = pool_[k];
    pooled.series = std::move(lines[k].series);
    ink(pooled);
    // QPointF compares to one part in 1e12: far below a pixel of the plot.
    if (pooled.places != lines[k].places) {
      pooled.places = std::move(lines[k].places);
      pooled.line->replace(pooled.places);
      ++costs_.filled;
    }
  }
  for (std::size_t k = lines.size(); k < drawn_; ++k) {
    pool_[k].places.clear();
    pool_[k].line->clear();
    ++costs_.emptied;
  }
  if (std::exchange(drawn_, lines.size()) != lines.size()) {
    Q_EMIT drawnLinesChanged();
  }
}

GraphsLineFeeder::Pooled GraphsLineFeeder::make_line(int position) {
  auto* const line = new QLineSeries{view_};
  line->setZValue(position);
  // A square or round cap would reach half a line width into a gap.
  line->setCapStyle(Qt::FlatCap);
  // A peak keeps its height: a miter shoots past it, a bevel stops short.
  line->setJoinStyle(Qt::RoundJoin);
  // GraphsView's C++ class is private; its addSeries can be invoked.
  QMetaObject::invokeMethod(view_, "addSeries", Q_ARG(QObject*, line));
  ++costs_.made;
  return {.line = line, .series = {}, .places = {}, .pen = std::nullopt};
}

QColor GraphsLineFeeder::color_of(const app::PaneSeries& series) const {
  const QList<QColor>& colors =
      series.letter.isEmpty() ? style_.series_colors : style_.slot_colors;
  return colors.value(series.swatch, Qt::gray);
}

GraphsLineFeeder::Pen GraphsLineFeeder::pen_of(
    const app::PaneSeries& series) const {
  return {.color = color_of(series),
          .width =
              series.observed ? style_.line_width : style_.secondary_line_width,
          .dash = series.predicted ? style_.predicted_dash : QList<double>{}};
}

void GraphsLineFeeder::ink(Pooled& pooled) {
  Pen pen = pen_of(pooled.series);
  if (pooled.pen == pen) {
    return;
  }
  QLineSeries& line = *pooled.line;
  line.setColor(pen.color);
  line.setWidth(pen.width);
  line.setStrokeStyle(pen.dash.isEmpty() ? QLineSeries::StrokeStyle::SolidLine
                                         : QLineSeries::StrokeStyle::DashLine);
  if (not pen.dash.isEmpty()) {
    line.setDashPattern(pen.dash);
  }
  // Qt Graphs 6.11's setColor asks for no redraw, unlike the others ("A line's
  // new color waits for another change", test_graphs_facts.cpp).
  Q_EMIT line.update();
  pooled.pen = std::move(pen);
  ++costs_.restyled;
}

void GraphsLineFeeder::show_markers() {
  markers_.stage(core::to_vector(
      shown_markers_ | std::views::transform([this](const Marker& m) {
        return app::ChartListModel::Row{
            .key = 0,
            .cells = {m.place.x(), m.place.y(),
                      QVariant::fromValue(color_of(m.series))}};
      })));
  markers_.commit();
  markers_.announce();
}

}  // namespace mov::ui
