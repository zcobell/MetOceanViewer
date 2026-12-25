// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/viewport.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>

#include "mov/core/finite.hpp"
#include "mov/core/time.hpp"
#include "mov/view/time_steps.hpp"
#include "saturated.hpp"

namespace mov::view {

namespace {

using core::Time;
using core::TimeRange;
using Duration = Time::duration;

constexpr Duration::rep time_limit = core::max_abs_time_ms;
constexpr Time earliest{Duration{-time_limit}};
constexpr Time latest{Duration{time_limit}};
constexpr Duration one_ms{1};

// Within +-max_abs_time_ms every width is below 2^54 and every sum of a
// time and a width below 2^55: no int64 arithmetic below overflows.
[[nodiscard]] Duration width_of(TimeRange r) noexcept {
  return r.end() - r.begin();
}

[[nodiscard]] double as_double(Duration d) noexcept {
  return static_cast<double>(d.count());
}

// A count of milliseconds as a duration: rounded half away from zero, and
// saturated (detail::saturated_int64), so every double converts. Callers
// clamp their values far inside.
[[nodiscard]] Duration to_duration(double ms) noexcept {
  return Duration{detail::saturated_int64(ms)};
}

// The span within +-max_abs_time_ms; a span wholly beyond one limit
// becomes its last (or first) millisecond inside.
[[nodiscard]] TimeRange clamped_span(TimeRange span) noexcept {
  const Time begin = std::clamp(span.begin(), earliest, latest - one_ms);
  const Time end = std::clamp(span.end(), begin + one_ms, latest);
  return *TimeRange::make(begin, end);  // begin < end by the clamps
}

// The larger of minimum_window_floor and 10 x the smallest step, at most
// the span's width. A step that is not positive counts as none (the clamp
// at zero), and one past the time limit saturates there, so the tenfold
// cannot overflow.
[[nodiscard]] Duration minimum_for(
    TimeRange span, std::optional<Duration> smallest_step) noexcept {
  constexpr Duration::rep tenfold = 10;
  const Duration step = std::clamp(smallest_step.value_or(Duration::zero()),
                                   Duration::zero(), Duration{time_limit});
  return std::min(std::max(minimum_window_floor, step * tenfold),
                  width_of(span));
}

}  // namespace

Viewport Viewport::make(TimeRange span,
                        std::optional<Duration> smallest_step) noexcept {
  const TimeRange inside = clamped_span(span);
  return Viewport{inside, inside, minimum_for(inside, smallest_step)};
}

Viewport Viewport::with_window(Time begin, Duration width) const noexcept {
  const Time start = std::clamp(begin, span_.begin(), span_.end() - width);
  return Viewport{span_, *TimeRange::make(start, start + width), minimum_};
}

Viewport Viewport::zoomed(Time anchor, double factor) const noexcept {
  if (not core::is_finite(factor) or not(factor > 0.0)) {
    return *this;
  }
  const double clamped_factor =
      std::clamp(factor, 1.0 / max_zoom_factor, max_zoom_factor);
  const Duration width = width_of(window_);
  const Duration span_width = width_of(span_);
  const double new_width_ms =
      std::clamp(as_double(width) * clamped_factor, as_double(minimum_),
                 as_double(span_width));
  // Out to all but a sliver of the span is out to all of it: many small steps
  // out rarely multiply to the exact inverse of those in.
  constexpr double all_but_a_sliver = 0.9999;
  if (factor > 1.0 and
      new_width_ms >= all_but_a_sliver * as_double(span_width)) {
    return reset();
  }
  const Duration new_width =
      std::clamp(to_duration(new_width_ms), minimum_, span_width);
  const Time at = std::clamp(anchor, window_.begin(), window_.end());
  const double share = as_double(at - window_.begin()) / as_double(width);
  return with_window(at - to_duration(share * as_double(new_width)), new_width);
}

Viewport Viewport::panned(Duration by) const noexcept {
  // Clamped as a delta, so begin + by cannot overflow (Duration::max() is
  // End); with_window's own clamp is then a no-op.
  const Duration back = span_.begin() - window_.begin();  // <= 0
  const Duration ahead = span_.end() - window_.end();     // >= 0
  return with_window(window_.begin() + std::clamp(by, back, ahead),
                     width_of(window_));
}

Viewport Viewport::panned_by_fraction(double fraction) const noexcept {
  if (not core::is_finite(fraction)) {
    return *this;
  }
  // Clamped in double first, so the conversion sees a value inside the
  // span (below 2^54 ms) and never relies on its saturation.
  const double back = as_double(span_.begin() - window_.begin());
  const double ahead = as_double(span_.end() - window_.end());
  const double move =
      std::clamp(fraction * as_double(width_of(window_)), back, ahead);
  return panned(to_duration(move));
}

Viewport Viewport::starting_at(Time begin) const noexcept {
  return with_window(begin, width_of(window_));
}

// The window is at least minimum_ wide, so the clamps' ends are in order.
Viewport Viewport::with_start(Time begin) const noexcept {
  const Time start = std::clamp(begin, span_.begin(), window_.end() - minimum_);
  return with_window(start, window_.end() - start);
}

Viewport Viewport::with_end(Time end) const noexcept {
  const Time last = std::clamp(end, window_.begin() + minimum_, span_.end());
  return with_window(window_.begin(), last - window_.begin());
}

Viewport Viewport::reset() const noexcept {
  return Viewport{span_, span_, minimum_};
}

Viewport Viewport::clamped_into(
    TimeRange span, std::optional<Duration> smallest_step) const noexcept {
  const Viewport fresh = make(span, smallest_step);
  if (at_full_span()) {
    return fresh;
  }
  const Duration width =
      std::clamp(width_of(window_), fresh.minimum_, width_of(fresh.span_));
  return fresh.with_window(window_.begin(), width);
}

Time Viewport::time_at(double fraction) const noexcept {
  const double share =
      std::isnan(fraction) ? 0.0 : std::clamp(fraction, 0.0, 1.0);
  return window_.begin() + to_duration(share * as_double(width_of(window_)));
}

double Viewport::fraction_of(Time t) const noexcept {
  return detail::fraction_in(window_, t);
}

}  // namespace mov::view
