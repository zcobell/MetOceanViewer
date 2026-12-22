// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/viewport.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>

#include "mov/core/detail/numeric.hpp"
#include "mov/core/finite.hpp"
#include "mov/core/time.hpp"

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
// saturated at +-2^60 ms (NaN at the positive limit), so every double
// converts. Callers clamp their values far inside.
[[nodiscard]] Duration to_duration(double ms) noexcept {
  constexpr double limit = 0x1.0p60;
  constexpr Duration::rep saturated = Duration::rep{1} << 60;
  if (not(core::detail::magnitude(ms) < limit)) {
    return Duration{ms < 0.0 ? -saturated : saturated};
  }
  return Duration{core::detail::round_half_away(ms)};
}

// The span within +-max_abs_time_ms; a span wholly beyond one limit
// becomes its last (or first) millisecond inside.
[[nodiscard]] TimeRange clamped_span(TimeRange span) noexcept {
  const Time begin = std::clamp(span.begin(), earliest, latest - one_ms);
  const Time end = std::clamp(span.end(), begin + one_ms, latest);
  return *TimeRange::make(begin, end);  // begin < end by the clamps
}

[[nodiscard]] Duration minimum_for(
    TimeRange span, std::optional<Duration> smallest_step) noexcept {
  constexpr Duration::rep tenfold = 10;
  Duration minimum = minimum_window_floor;
  if (smallest_step and *smallest_step > Duration::zero()) {
    // Steps past the time limit saturate: the span bounds them below.
    const Duration step = std::min(*smallest_step, Duration{time_limit});
    minimum = std::max(minimum, step * tenfold);
  }
  return std::min(minimum, width_of(span));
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
  const Duration new_width =
      std::clamp(to_duration(new_width_ms), minimum_, span_width);
  const Time at = std::clamp(anchor, window_.begin(), window_.end());
  const double share = as_double(at - window_.begin()) / as_double(width);
  return with_window(at - to_duration(share * as_double(new_width)), new_width);
}

Viewport Viewport::panned(Duration by) const noexcept {
  const Duration back = span_.begin() - window_.begin();  // <= 0
  const Duration ahead = span_.end() - window_.end();     // >= 0
  const Duration move = std::clamp(by, back, ahead);
  return Viewport{
      span_, *TimeRange::make(window_.begin() + move, window_.end() + move),
      minimum_};
}

Viewport Viewport::panned_by_fraction(double fraction) const noexcept {
  if (not core::is_finite(fraction)) {
    return *this;
  }
  const double back = as_double(span_.begin() - window_.begin());
  const double ahead = as_double(span_.end() - window_.end());
  const double move =
      std::clamp(fraction * as_double(width_of(window_)), back, ahead);
  return panned(to_duration(move));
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
      core::detail::is_nan(fraction) ? 0.0 : std::clamp(fraction, 0.0, 1.0);
  return window_.begin() + to_duration(share * as_double(width_of(window_)));
}

double Viewport::fraction_of(Time t) const noexcept {
  // As doubles: t may be any time, and t - begin could overflow int64.
  const double from_start =
      static_cast<double>(t.time_since_epoch().count()) -
      static_cast<double>(window_.begin().time_since_epoch().count());
  return from_start / as_double(width_of(window_));
}

}  // namespace mov::view
