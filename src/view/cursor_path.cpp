// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/cursor_path.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <ranges>
#include <span>
#include <vector>

#include "mov/core/time.hpp"
#include "mov/view/plot_series.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/time_steps.hpp"
#include "saturated.hpp"

namespace mov::view {
namespace {

using core::Time;

/// The later of two neighbouring times when it is the nearer to `at`.
[[nodiscard]] Time nearer(Time earlier, Time later, Time at) noexcept {
  return detail::distance(later, at) < detail::distance(earlier, at) ? later
                                                                     : earlier;
}

/// A sample the line runs across: no stop.
[[nodiscard]] bool is_passed(const ShownSeries& s, std::size_t sample) {
  return s.series().samples()[sample].is_missing() and
         s.plot().nearest_on_line(s.series().times()[sample]).has_value();
}

/// The first stop of `s` after `t`; nullopt when there is none.
[[nodiscard]] std::optional<Time> stop_after(const ShownSeries& s, Time t) {
  const std::span<const Time> times = s.series().times();
  const auto it = std::ranges::upper_bound(times, t);
  if (it == times.end()) {
    return std::nullopt;
  }
  // The line that runs across a sample runs to a value.
  return is_passed(s, static_cast<std::size_t>(it - times.begin()))
             ? *std::ranges::upper_bound(s.plot().times(), *it)
             : *it;
}

/// The last stop of `s` before `t`; nullopt when there is none.
[[nodiscard]] std::optional<Time> stop_before(const ShownSeries& s, Time t) {
  const std::span<const Time> times = s.series().times();
  const auto it = std::ranges::lower_bound(times, t);
  if (it == times.begin()) {
    return std::nullopt;
  }
  const auto last = std::ranges::prev(it);
  return is_passed(s, static_cast<std::size_t>(last - times.begin()))
             ? *std::ranges::prev(
                   std::ranges::lower_bound(s.plot().times(), *last))
             : *last;
}

[[nodiscard]] bool is_stop(const ShownSeries& s, Time at) {
  const std::span<const Time> times = s.series().times();
  const auto it = std::ranges::lower_bound(times, at);
  return it != times.end() and *it == at and
         not is_passed(s, static_cast<std::size_t>(it - times.begin()));
}

/// The stop of `s` nearest `at`, which is a stop or between two. Within a leg
/// it always is, since both ends of a leg are stops: a path never gets the `at`
/// that is returned otherwise.
[[nodiscard]] Time stop_near(const ShownSeries& s, Time at) {
  if (is_stop(s, at)) {
    return at;
  }
  const std::optional<Time> before = stop_before(s, at);
  const std::optional<Time> after = stop_after(s, at);
  return before and after ? nearer(*before, *after, at) : at;
}

}  // namespace

CursorPath CursorPath::along(std::span<const ShownSeries* const> series,
                             core::TimeRange within) {
  CursorPath path;
  std::vector<Leg>& legs = path.legs_;
  for (const ShownSeries* const s : series) {
    const std::optional<Time> first = is_stop(*s, within.begin())
                                          ? std::optional{within.begin()}
                                          : stop_after(*s, within.begin());
    const std::optional<Time> last = stop_before(*s, within.end());
    if (not first or not last or *last < *first) {
      continue;
    }
    if (legs.empty()) {
      legs.push_back({.series = s, .first = *first, .last = *last});
      continue;
    }
    if (const auto on = stop_after(*s, legs.back().last); on and *on <= *last) {
      legs.push_back({.series = s, .first = *on, .last = *last});
    }
    if (const auto back = stop_before(*s, legs.front().first);
        back and *first <= *back) {
      legs.insert(legs.begin(), {.series = s, .first = *first, .last = *back});
    }
  }
  return path;
}

std::optional<Time> CursorPath::nearest(Time at) const {
  if (empty()) {
    return std::nullopt;
  }
  // The leg that ends at or after `at`, and what lies before that leg.
  const auto leg = std::ranges::lower_bound(legs_, at, {}, &Leg::last);
  if (leg == legs_.end()) {
    return legs_.back().last;
  }
  if (at >= leg->first) {
    return stop_near(*leg->series, at);
  }
  return leg == legs_.begin()
             ? leg->first
             : nearer(std::ranges::prev(leg)->last, leg->first, at);
}

std::optional<Time> CursorPath::after(Time t) const {
  const auto leg = std::ranges::upper_bound(legs_, t, {}, &Leg::last);
  if (leg == legs_.end()) {
    return std::nullopt;
  }
  return t < leg->first ? leg->first : stop_after(*leg->series, t);
}

std::optional<Time> CursorPath::before(Time t) const {
  const auto next = std::ranges::lower_bound(legs_, t, {}, &Leg::first);
  if (next == legs_.begin()) {
    return std::nullopt;
  }
  const Leg& leg = *std::ranges::prev(next);
  return t > leg.last ? leg.last : stop_before(*leg.series, t);
}

std::optional<Time> CursorPath::step(Time from, int count) const {
  std::optional<Time> at;
  for (std::int64_t left = std::abs(std::int64_t{count}); left > 0; --left) {
    const Time here = at.value_or(from);
    const auto next = count > 0 ? after(here) : before(here);
    if (not next) {
      break;
    }
    at = next;
  }
  return at ? at : nearest(from);
}

std::optional<Time> CursorPath::step(Time from, Time::duration by) const {
  const Time target{Time::duration{
      detail::saturated_sum(from.time_since_epoch().count(), by.count())}};
  const std::optional<Time> landed = nearest(target);
  if (not landed or by == Time::duration::zero()) {
    return landed;
  }
  const bool forward = by > Time::duration::zero();
  const bool moved = forward ? *landed > from : *landed < from;
  return moved ? landed : step(from, forward ? 1 : -1);
}

}  // namespace mov::view
