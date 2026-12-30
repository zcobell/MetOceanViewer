// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_surface.hpp"

#include <QList>
#include <QLocale>
#include <QObject>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_frame_models.hpp"
#include "mov/app/chart_keys.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_panes.hpp"
#include "mov/app/chart_readout.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/to_list.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/tick_label_places.hpp"
#include "mov/view/time_ticks.hpp"
#include "mov/view/viewport.hpp"
#include "mov/view/zone_offsets.hpp"

namespace mov::app {
namespace {

using core::Time;

[[nodiscard]] double to_ms(Time t) {
  return static_cast<double>(t.time_since_epoch().count());
}

[[nodiscard]] ChartWindow window_values(const view::Viewport& viewport,
                                        const view::ZoneOffsets& zone,
                                        const QLocale& locale) {
  return {
      .start_ms = to_ms(viewport.window().begin()),
      .end_ms = to_ms(viewport.window().end()),
      .span_start_ms = to_ms(viewport.span().begin()),
      .span_end_ms = to_ms(viewport.span().end()),
      .at_full_span = viewport.at_full_span(),
      .text = chart_words::window(locale, viewport.window(), zone),
      .full_text = chart_words::window_in_full(locale, viewport.window(), zone),
  };
}

[[nodiscard]] double length_or_zero(double px) noexcept {
  return std::isfinite(px) and px > 0.0 ? px : 0.0;
}

/// `geometry` with every length that is not finite or not positive as 0, and
/// such a pixel ratio as 1.
[[nodiscard]] SurfaceGeometry sanitized(SurfaceGeometry geometry) {
  for (double* const px :
       {&geometry.width_px, &geometry.time_labels.time_px,
        &geometry.time_labels.day_px, &geometry.time_labels.month_px,
        &geometry.min_value_spacing_px, &geometry.zoom_pill_px,
        &geometry.now_label_px, &geometry.overview_width_px,
        &geometry.observed_line_px, &geometry.other_line_px}) {
    *px = length_or_zero(*px);
  }
  std::ranges::transform(geometry.pane_heights_px,
                         geometry.pane_heights_px.begin(), length_or_zero);
  if (length_or_zero(geometry.device_pixel_ratio) == 0.0) {
    geometry.device_pixel_ratio = 1.0;
  }
  return geometry;
}

/// The size to draw at. At the top of the first pane stand the pill while
/// zoomed and the label "Now" while now is in the window, one behind the other.
[[nodiscard]] DrawingSize drawing_size(const SurfaceGeometry& geometry,
                                       const view::Viewport& viewport,
                                       Time now) {
  const double now_px = now_and_window(viewport.window(), now).inside
                            ? geometry.now_label_px
                            : 0.0;
  const double pill_px = viewport.at_full_span() ? 0.0 : geometry.zoom_pill_px;
  return {.width_px = geometry.width_px,
          .device_pixel_ratio = geometry.device_pixel_ratio,
          .pane_heights_px = geometry.pane_heights_px,
          .time_labels = geometry.time_labels,
          .min_value_spacing_px = geometry.min_value_spacing_px,
          .free_top_px = std::max(now_px, pill_px),
          .line_widths = geometry.line_widths()};
}

/// Runs `work` and adds the time it took to `total`.
template <class Work>
auto timed(std::chrono::nanoseconds& total, Work work) {
  const auto start = std::chrono::steady_clock::now();
  auto result = work();
  total += std::chrono::steady_clock::now() - start;
  return result;
}

[[nodiscard]] SeriesLines at_or_none(const std::vector<SeriesLines>& series,
                                     int index) {
  return index >= 0 and static_cast<std::size_t>(index) < series.size()
             ? series[static_cast<std::size_t>(index)]
             : SeriesLines{};
}

}  // namespace

ChartSurface::ChartSurface(Chart& chart, TimerSource& timers,
                           std::optional<std::size_t> max_panes)
    : chart_{&chart},
      max_panes_{max_panes},
      next_turn_{timers.make_timer([this] { run_turn(); })},
      keys_rest_{timers.make_timer([this] { announce(); })},
      tick_samples_{chart_words::widest_ticks(QLocale{}, std::nullopt,
                                              view::ZoneOffsets::utc())} {
  connect(chart_, &Chart::contentChanged, this, [this] {
    waiting_ = keyed();
    panes_are_new_ = true;
    on_series_changed({.drawing = true, .overview = true});
  });
  connect(chart_, &Chart::visibilityChanged, this,
          [this] { on_series_changed({.drawing = true, .overview = true}); });
  connect(chart_, &Chart::viewportChanged, this, [this] {
    drop_unseen_keyed();
    invalidate({.drawing = true, .overview = false});
  });
  connect(chart_, &Chart::nowChanged, this, [this] { invalidate({}); });
}

ChartSurface::~ChartSurface() = default;

// ---- Inputs ----

void ChartSurface::setActive(bool active) {
  if (active == active_) {
    return;
  }
  active_ = active;
  if (not active_) {
    keys_rest_->stop();
    clearHover();
    clearKeyedCursor();
  }
  if (has_work()) {
    arm();
  } else {
    next_turn_->stop();
  }
  Q_EMIT activeChanged();
}

void ChartSurface::setStacked(bool stacked) {
  const PaneLayout layout = stacked ? PaneLayout::stacked : PaneLayout::overlay;
  if (std::exchange(layout_, layout) == layout) {
    return;
  }
  panes_are_new_ = true;
  on_series_changed({.drawing = true, .overview = false});
  Q_EMIT stackedChanged();
}

void ChartSurface::setGeometry(const SurfaceGeometry& geometry) {
  const SurfaceGeometry before = std::exchange(geometry_, sanitized(geometry));
  if (geometry_ == before) {
    return;
  }
  invalidate(
      {.drawing = true,
       .overview = geometry_.overview_width_px != before.overview_width_px or
                   geometry_.device_pixel_ratio != before.device_pixel_ratio or
                   geometry_.time_labels != before.time_labels or
                   geometry_.line_widths() != before.line_widths()});
}

TimeLabelPlaces ChartSurface::placeTimeLabels(
    const TimeLabelSizes& sizes) const {
  if (not drawing_) {
    return {};
  }
  const std::vector<TimeTickMark>& ticks = drawing_->ticks;
  const auto label_of = [&](std::size_t i) {
    const bool measured = std::cmp_less(i, sizes.widths_px.size());
    return view::AxisLabelBox{
        .center_px = ticks[i].x,
        .width_px = measured ? sizes.widths_px[static_cast<qsizetype>(i)]
                             : std::numeric_limits<double>::infinity(),
        .rank = ticks[i].names_date ? view::AxisLabelRank::date
                                    : view::AxisLabelRank::time};
  };
  const auto every_tick = std::views::iota(std::size_t{0}, ticks.size());
  std::vector<view::AxisLabelBox> labels =
      core::to_vector(every_tick | std::views::transform(label_of));
  if (readout_.now.shown and sizes.now_width_px > 0.0) {
    labels.push_back({.center_px = readout_.now.x,
                      .width_px = sizes.now_width_px,
                      .rank = view::AxisLabelRank::now});
  }
  const std::vector<std::optional<double>> centers =
      view::place_tick_labels(labels, drawing_->width_px, sizes.gap_px);
  const auto place = [&](std::size_t i) {
    const double at = labels[i].center_px;
    return TimeLabelPlace{.shown = centers[i].has_value(),
                          .shift_px = centers[i].value_or(at) - at};
  };
  return {.ticks = to_list(every_tick | std::views::transform(place)),
          .now = labels.size() > ticks.size() ? place(ticks.size())
                                              : TimeLabelPlace{}};
}

void ChartSurface::setHover(double fraction) {
  if (std::isnan(fraction)) {
    clearHover();
    return;
  }
  const double at = std::clamp(fraction, 0.0, 1.0);
  if (std::exchange(pointer_, at) != at) {
    set_cursor(view::PointerAt{.fraction = at});
  }
}

void ChartSurface::clearHover() {
  pointer_.reset();
  if (std::holds_alternative<view::PointerAt>(cursor_)) {
    set_cursor(view::NoCursor{});
  }
}

bool ChartSurface::clearKeyedCursor() {
  // Nobody sees one that waits: it is no reason to keep the key.
  waiting_.reset();
  if (not std::holds_alternative<view::KeyedAt>(cursor_)) {
    return false;
  }
  set_cursor(view::NoCursor{});
  return true;
}

bool ChartSurface::paneGoesWith(int index) const {
  return drawing_ and drawing_->panes.size() > 1 and
         std::ranges::any_of(drawing_->panes, [index](const PaneDrawing& pane) {
           return pane.series.size() == 1 and
                  std::cmp_equal(pane.series.front(), index);
         });
}

void ChartSurface::announceWindow() { rest_then_announce(Keyed::window); }

void ChartSurface::stepCursor(int samples) {
  step(SampleSteps{.count = samples});
}

void ChartSurface::stepCursorByTick(int ticks) {
  if (drawing_ and drawing_->step) {
    step(TickSteps{.count = ticks, .step = *drawing_->step});
  } else {
    stepCursor(ticks);
  }
}

std::optional<Time> ChartSurface::keyed() const {
  const auto* const keyed = std::get_if<view::KeyedAt>(&cursor_);
  return keyed != nullptr ? std::optional{keyed->at} : waiting_;
}

void ChartSurface::restore_keyed(std::optional<Time> at) {
  if (at and not std::holds_alternative<view::PointerAt>(cursor_)) {
    cursor_ = view::KeyedAt{.at = *at};
  }
}

void ChartSurface::step(const KeyStep& step) {
  const auto& viewport = chart_->viewport();
  if (not viewport) {
    return;
  }
  const std::optional<Time> at =
      stepped(panes_drawn(), *viewport, cursor_, step);
  if (not at) {
    return;
  }
  const view::Cursor next = view::KeyedAt{.at = *at};
  if (next != cursor_) {
    rest_then_announce(Keyed::crosshair);
  }
  set_cursor(next);
  if (not viewport->window().contains(*at)) {
    chart_->bring_into_window(*at);
    chart_->describeNow();
  }
}

void ChartSurface::set_cursor(const view::Cursor& cursor) {
  waiting_.reset();
  if (std::exchange(cursor_, cursor) != cursor) {
    invalidate({});
  }
}

void ChartSurface::on_series_changed(Stale what) {
  // The sample the keyboard was at may be gone: the nearest one now.
  if (const std::optional<Time> from = keyed()) {
    const auto& viewport = chart_->viewport();
    if (const std::optional<Time> at =
            viewport ? anchored(panes_drawn(), *viewport, *from)
                     : std::nullopt) {
      cursor_ = view::KeyedAt{.at = *at};
      waiting_.reset();
    } else {
      cursor_ = view::NoCursor{};
    }
    drop_unseen_keyed();
  }
  invalidate(what);
}

void ChartSurface::drop_unseen_keyed() {
  const std::optional<Time> at = keyed();
  const auto& viewport = chart_->viewport();
  if (at and not(viewport and viewport->window().contains(*at))) {
    cursor_ = view::NoCursor{};
    waiting_.reset();
  }
}

void ChartSurface::rest_then_announce(Keyed what) {
  keyed_last_ = what;
  keys_rest_->start(announce_time);
}

void ChartSurface::announce() {
  switch (keyed_last_) {
    case Keyed::window:
      // There is none without samples.
      if (not window_.full_text.isEmpty()) {
        Q_EMIT announced(window_.full_text);
      }
      return;
    case Keyed::crosshair:
      // Unless the pointer or Escape has it by now.
      if (readout_.cursor.keyed) {
        Q_EMIT announced(readout_.cursor.description);
      }
      return;
  }
}

void ChartSurface::invalidate(Stale what) {
  stale_.drawing |= what.drawing;
  stale_.overview |= what.overview;
  frame_due_ = true;
  arm();
}

bool ChartSurface::has_work() const {
  const bool cleared = drawing_ and not chart_->viewport();
  return frame_due_ and (active_ or cleared);
}

void ChartSurface::arm() {
  if (has_work() and not next_turn_->active()) {
    next_turn_->start(std::chrono::milliseconds{0});
  }
}

PaneChoice ChartSurface::panes_drawn() const {
  return {.content = chart_->content(),
          .visible = chart_->visibility(),
          .layout = layout_,
          .max_panes = max_panes_};
}

// ---- One turn ----

ChartSurface::Next::Redrawn ChartSurface::redraw(Time now) {
  const ChartContent& content = chart_->content();
  const bool keep_ranges = drawing_ and not panes_are_new_;
  const QLocale locale;
  Next::Redrawn out;
  // Of the content, and too many texts to make for every frame of a pan.
  out.tick_samples =
      panes_are_new_
          ? chart_words::widest_ticks(locale, content.span(), content.zone())
          : tick_samples_;
  if (const auto& viewport = chart_->viewport()) {
    out.drawing = make_drawing({.panes = panes_drawn(),
                                .viewport = *viewport,
                                .size = drawing_size(geometry_, *viewport, now),
                                .now = now,
                                .previous = keep_ranges ? &*drawing_ : nullptr,
                                .locale = locale});
    out.window = window_values(*viewport, content.zone(), locale);
  }
  out.rows = models_.rows_of(out.drawing ? &*out.drawing : nullptr);
  return out;
}

void ChartSurface::run_turn() {
  if (not has_work()) {  // cleared, and filled again before this turn
    return;
  }
  Stale stale = std::exchange(stale_, {});
  frame_due_ = false;
  const Time now = chart_->now();
  // The minute moved now across an end of the window: the first pane's room
  // for its label and the words of an empty pane depend on it.
  if (drawing_ and now_and_window(drawing_->viewport.window(), now) !=
                       drawing_->now_in_window) {
    stale.drawing = true;
  }

  Next next;
  if (stale.drawing) {
    next.redrawn = timed(costs_.drawing, [&] { return redraw(now); });
    panes_are_new_ = false;
    ++costs_.drawings;
  }
  // A surface without an overview has none to compute, nor to clear.
  if (stale.overview and
      (geometry_.overview_width_px > 0.0 or not overview_.dates.empty() or
       not overview_.series.empty())) {
    next.overview = timed(costs_.overview, [&] {
      return make_overview(chart_->content(), chart_->visibility(),
                           {.width_px = geometry_.overview_width_px,
                            .device_pixel_ratio = geometry_.device_pixel_ratio,
                            .time_labels = geometry_.time_labels,
                            .line_widths = geometry_.line_widths()},
                           QLocale{});
    });
    ++costs_.overviews;
  }
  const std::optional<Drawing>& drawing =
      next.redrawn ? next.redrawn->drawing : drawing_;
  next.readout = timed(costs_.readout, [&] {
    return make_readout(chart_->content(), chart_->visibility(),
                        drawing ? &*drawing : nullptr, cursor_, now, QLocale{});
  });
  next.readout_rows = timed(costs_.readout, [&] {
    return ReadoutListModel::rows(next.readout.rows);
  });
  ++costs_.readouts;

  const auto start = std::chrono::steady_clock::now();
  publish(std::move(next));
  costs_.publishing += std::chrono::steady_clock::now() - start;
}

void ChartSurface::publish(Next next) {
  const bool redrawn = next.redrawn.has_value();
  const bool new_overview = next.overview.has_value();
  const bool cursor_moved = next.readout.cursor != readout_.cursor;
  const bool now_moved = next.readout.now != readout_.now;
  const bool new_samples =
      redrawn and next.redrawn->tick_samples != tick_samples_;

  // The whole old frame can be read until here...
  models_.stage(
      redrawn ? std::optional{std::move(next.redrawn->rows)} : std::nullopt,
      std::move(next.readout_rows));
  // ...nothing is signalled while it changes...
  models_.commit();
  if (redrawn) {
    drawing_ = std::move(next.redrawn->drawing);
    window_ = std::move(next.redrawn->window);
    tick_samples_ = std::move(next.redrawn->tick_samples);
  }
  if (new_overview) {
    overview_ = *std::move(next.overview);
  }
  readout_ = std::move(next.readout);
  // ...and from here on the whole new one can.
  models_.announce();
  if (redrawn) {
    Q_EMIT drawingChanged();
  }
  if (new_overview) {
    Q_EMIT overviewChanged();
  }
  if (new_samples) {
    Q_EMIT tickSamplesChanged();
  }
  if (cursor_moved) {
    Q_EMIT cursorChanged();
  }
  if (now_moved) {
    Q_EMIT nowChanged();
  }
}

// ---- The frame ----

QList<QList<QPointF>> ChartSurface::lines(int index) const {
  return drawing_ ? at_or_none(drawing_->series, index).lines
                  : QList<QList<QPointF>>{};
}

QList<QPointF> ChartSurface::markers(int index) const {
  return drawing_ ? at_or_none(drawing_->series, index).markers
                  : QList<QPointF>{};
}

QList<QList<QPointF>> ChartSurface::overview_lines(int index) const {
  return at_or_none(overview_.series, index).lines;
}

QList<QPointF> ChartSurface::overview_markers(int index) const {
  return at_or_none(overview_.series, index).markers;
}

QString ChartSurface::zoneText() const {
  return drawing_ ? drawing_->zone : QString{};
}

QStringList ChartSurface::omittedPanes() const {
  return drawing_ ? drawing_->omitted_panes : QStringList{};
}

int ChartSurface::drawnSeriesCount() const {
  return static_cast<int>(
      std::ranges::count_if(readout_.rows, &ReadoutRow::drawn));
}

SurfaceCosts ChartSurface::take_costs() noexcept {
  return std::exchange(costs_, {});
}

}  // namespace mov::app
