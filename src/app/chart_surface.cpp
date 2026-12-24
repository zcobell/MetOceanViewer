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
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_readout.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/time.hpp"
#include "mov/view/cursor_steps.hpp"
#include "mov/view/time_ticks.hpp"
#include "mov/view/viewport.hpp"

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

[[nodiscard]] Time::duration length_of(const view::TimeStep& step) {
  return std::visit(
      core::Overloaded{
          [](view::ClockStep s) { return Time::duration{s.length}; },
          [](view::DayStep s) {
            return Time::duration{std::chrono::days{s.count}};
          },
          [](view::MonthStep s) {
            return Time::duration{std::chrono::months{s.count}};
          }},
      step);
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
      next_turn_{timers.make_timer([this] { compute_frame(); })} {
  connect(chart_, &Chart::contentChanged, this,
          &ChartSurface::on_content_changed);
  connect(chart_, &Chart::visibilityChanged, this, [this] {
    invalidate({.drawing = true, .overview = true, .readout = true});
  });
  connect(chart_, &Chart::viewportChanged, this, [this] {
    invalidate({.drawing = true, .overview = false, .readout = true});
  });
  connect(chart_, &Chart::nowChanged, this, [this] {
    invalidate({.drawing = false, .overview = false, .readout = true});
  });
}

ChartSurface::~ChartSurface() = default;

// ---- Inputs ----

void ChartSurface::setActive(bool active) {
  if (active == active_) {
    return;
  }
  active_ = active;
  if (active_) {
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
  invalidate({.drawing = true, .overview = false, .readout = true});
  Q_EMIT stackedChanged();
}

void ChartSurface::setGeometry(const SurfaceGeometry& geometry) {
  const SurfaceGeometry before = std::exchange(geometry_, sanitized(geometry));
  if (geometry_ == before) {
    return;
  }
  const bool overview =
      geometry_.overview_width_px != before.overview_width_px or
      geometry_.device_pixel_ratio != before.device_pixel_ratio;
  invalidate({.drawing = true, .overview = overview, .readout = true});
}

void ChartSurface::setHover(double fraction) {
  if (std::isnan(fraction)) {
    set_cursor(view::NoCursor{});
    return;
  }
  set_cursor(view::PointerAt{.fraction = std::clamp(fraction, 0.0, 1.0)});
}

void ChartSurface::clearHover() {
  if (std::holds_alternative<view::PointerAt>(cursor_)) {
    clearCursor();
  }
}

void ChartSurface::clearCursor() { set_cursor(view::NoCursor{}); }

void ChartSurface::stepCursor(int samples) {
  const std::span<const Time> times = keyboard_times();
  if (times.empty()) {
    return;
  }
  const std::optional<Time> from = cursor_time();
  const std::optional<Time> to =
      from ? view::step_samples(times, *from, samples)
           : view::nearest_sample(times, chart_->viewport()->time_at(0.5));
  key_cursor_to(*to);  // there is a sample
}

void ChartSurface::stepCursorByTick(int ticks) {
  const std::span<const Time> times = keyboard_times();
  const std::optional<Time> from = cursor_time();
  if (times.empty() or not from or not drawing_ or not drawing_->step) {
    stepCursor(ticks);
    return;
  }
  // A step is at most 10,000 years, so 1,000 of them fit a duration.
  const Time::duration by =
      length_of(*drawing_->step) * std::clamp(ticks, -1000, 1000);
  key_cursor_to(*view::step_duration(times, *from, by));
}

std::span<const Time> ChartSurface::keyboard_times() const {
  if (not chart_->viewport()) {
    return {};
  }
  const auto primary = primary_series(chart_->content(), chart_->visibility(),
                                      chart_->viewport()->window());
  return primary ? chart_->content().series()[*primary].series->series().times()
                 : std::span<const Time>{};
}

std::optional<Time> ChartSurface::cursor_time() const {
  return std::visit(
      core::Overloaded{
          [](view::NoCursor) { return std::optional<Time>{}; },
          [this](view::PointerAt p) {
            return chart_->viewport()
                       ? std::optional{chart_->viewport()->time_at(p.fraction)}
                       : std::nullopt;
          },
          [](view::KeyedAt k) { return std::optional{k.at}; }},
      cursor_);
}

void ChartSurface::key_cursor_to(Time at) {
  set_cursor(view::KeyedAt{.at = at});
  if (not chart_->viewport()->window().contains(at)) {
    chart_->bring_into_window(at);
    chart_->describeNow();
  }
}

void ChartSurface::set_cursor(const view::Cursor& cursor) {
  if (std::exchange(cursor_, cursor) != cursor) {
    invalidate({.drawing = false, .overview = false, .readout = true});
  }
}

void ChartSurface::on_content_changed() {
  panes_are_new_ = true;
  // The sample the keyboard was at may be gone: the nearest one now.
  if (const auto* const keyed = std::get_if<view::KeyedAt>(&cursor_)) {
    const auto at = view::nearest_sample(keyboard_times(), keyed->at);
    cursor_ = at ? view::Cursor{view::KeyedAt{.at = *at}}
                 : view::Cursor{view::NoCursor{}};
  }
  invalidate({.drawing = true, .overview = true, .readout = true});
}

void ChartSurface::invalidate(Stale what) {
  stale_.drawing |= what.drawing;
  stale_.overview |= what.overview;
  stale_.readout |= what.readout;
  arm();
}

void ChartSurface::arm() {
  if (active_ and stale_.any() and not next_turn_->active()) {
    next_turn_->start(std::chrono::milliseconds{0});
  }
}

// ---- One turn ----

std::optional<Drawing> ChartSurface::draw(Time now) const {
  if (not chart_->viewport()) {
    return std::nullopt;
  }
  return make_drawing(
      {.content = chart_->content(),
       .visible = chart_->visibility(),
       .layout = layout_,
       .viewport = *chart_->viewport(),
       .geometry = geometry_,
       .now = now,
       .max_panes = max_panes_,
       .previous = drawing_ and not panes_are_new_ ? &*drawing_ : nullptr,
       .locale = QLocale{}});
}

void ChartSurface::compute_frame() {
  Stale stale = std::exchange(stale_, {});
  const Time now = chart_->now();
  // The minute moved now across an end of the window: the first pane's room
  // for its label and the words of an empty pane depend on it.
  if (drawing_ and
      now_and_window(drawing_->viewport.window(), now) != drawing_->now) {
    stale.drawing = true;
  }

  Next next;
  if (stale.drawing) {
    next.redrawn = true;
    next.drawing = timed(costs_.drawing, [&] { return draw(now); });
    if (next.drawing) {
      next.window = window_values(next.drawing->viewport,
                                  chart_->content().zone(), QLocale{});
    }
    panes_are_new_ = false;
    ++costs_.drawings;
  }
  // A surface without an overview has none to compute, nor to clear.
  if (stale.overview and
      (geometry_.overview_width_px > 0.0 or not overview_.series.empty())) {
    next.overview = timed(costs_.overview, [&] {
      return make_overview(chart_->content(), chart_->visibility(),
                           geometry_.overview_width_px,
                           geometry_.device_pixel_ratio);
    });
    ++costs_.overviews;
  }
  const std::optional<Drawing>& drawing =
      next.redrawn ? next.drawing : drawing_;
  next.readout = timed(costs_.readout, [&] {
    return make_readout(chart_->content(), chart_->visibility(),
                        drawing ? &*drawing : nullptr, cursor_, now, QLocale{});
  });
  ++costs_.readouts;

  const auto start = std::chrono::steady_clock::now();
  publish(std::move(next));
  costs_.publishing += std::chrono::steady_clock::now() - start;
}

void ChartSurface::publish(Next next) {
  // All rows first: from the first signal on, a slot may change the chart.
  // The order matters: a pane's delegate shows the ticks and the readout, so
  // the panes come last (ChartListModel).
  struct Change {
    ChartListModel* model;
    std::vector<ChartListModel::Row> rows;
  };
  std::vector<Change> changes;
  std::vector<ChartListModel::Row> pane_rows;
  if (next.redrawn) {
    const std::span<const PaneDrawing> panes =
        next.drawing ? std::span<const PaneDrawing>{next.drawing->panes}
                     : std::span<const PaneDrawing>{};
    for (const PaneDrawing& pane : panes) {
      changes.push_back({.model = &value_ticks_of(pane.key),
                         .rows = ValueTickListModel::rows(pane.ticks)});
    }
    changes.push_back(
        {.model = &ticks_,
         .rows = next.drawing ? TimeTickListModel::rows(next.drawing->ticks)
                              : std::vector<ChartListModel::Row>{}});
    pane_rows =
        PaneListModel::rows(panes, chart_->content().series(), value_ticks_);
  }
  changes.push_back({.model = &readout_rows_,
                     .rows = ReadoutListModel::rows(next.readout.rows)});
  if (next.redrawn) {
    changes.push_back({.model = &panes_, .rows = std::move(pane_rows)});
  }
  const bool cursor_moved = next.readout.cursor != readout_.cursor;
  const bool now_moved = next.readout.now != readout_.now;
  const bool new_overview = next.overview.has_value();

  // The whole old frame can be read until here...
  for (Change& change : changes) {
    change.model->stage(std::move(change.rows));
  }
  // ...nothing is signalled while it changes...
  for (const Change& change : changes) {
    change.model->commit();
  }
  if (next.redrawn) {
    drawing_ = std::move(next.drawing);
    window_ = std::move(next.window);
  }
  if (next.overview) {
    overview_ = *std::move(next.overview);
  }
  readout_ = std::move(next.readout);
  // ...and from here on the whole new one can.
  for (const Change& change : changes) {
    change.model->announce();
  }
  if (next.redrawn) {
    Q_EMIT drawingChanged();
  }
  if (new_overview) {
    Q_EMIT overviewChanged();
  }
  if (cursor_moved) {
    Q_EMIT cursorChanged();
  }
  if (now_moved) {
    Q_EMIT nowChanged();
  }
}

ValueTickListModel& ChartSurface::value_ticks_of(std::size_t key) {
  if (key >= value_ticks_.size()) {
    value_ticks_.resize(key + 1, nullptr);
  }
  if (value_ticks_[key] == nullptr) {
    value_ticks_[key] = new ValueTickListModel{this};
  }
  return *value_ticks_[key];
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

QList<QPointF> ChartSurface::overviewMarkers(int index) const {
  return at_or_none(overview_.series, index).markers;
}

QString ChartSurface::zoneText() const {
  return drawing_ ? drawing_->zone : QString{};
}

QStringList ChartSurface::omittedPanes() const {
  return drawing_ ? drawing_->omitted_panes : QStringList{};
}

SurfaceCosts ChartSurface::take_costs() noexcept {
  return std::exchange(costs_, {});
}

}  // namespace mov::app
