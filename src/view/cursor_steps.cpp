// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/cursor_steps.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>

#include "mov/core/time.hpp"
#include "mov/view/plot_series.hpp"
#include "saturated.hpp"

namespace mov::view {

using core::Time;

std::optional<Time> nearest_sample(std::span<const Time> times,
                                   Time at) noexcept {
  if (times.empty()) {
    return std::nullopt;
  }
  // The largest duration does not reach every time from every other, so the
  // ends stand in for a time further away than that.
  const auto i = nearest_time(times, at, Time::duration::max());
  if (i) {
    return times[*i];
  }
  return at < times.front() ? times.front() : times.back();
}

std::optional<Time> step_samples(std::span<const Time> times, Time from,
                                 int count) noexcept {
  if (times.empty()) {
    return std::nullopt;
  }
  if (count == 0) {
    return nearest_sample(times, from);
  }
  // Forward from the samples at or before `from`, backward from those before
  // it: each side counts its first sample as one step.
  const auto size = static_cast<std::int64_t>(times.size());
  const auto it = count > 0 ? std::ranges::upper_bound(times, from)
                            : std::ranges::lower_bound(times, from);
  const std::int64_t target =
      (it - times.begin()) + (count > 0 ? std::int64_t{count} - 1 : count);
  return times[static_cast<std::size_t>(
      std::clamp<std::int64_t>(target, 0, size - 1))];
}

std::optional<Time> step_duration(std::span<const Time> times, Time from,
                                  Time::duration by) noexcept {
  const Time target{Time::duration{
      detail::saturated_sum(from.time_since_epoch().count(), by.count())}};
  const std::optional<Time> landed = nearest_sample(times, target);
  if (not landed or by == Time::duration::zero()) {
    return landed;
  }
  const bool moved =
      by > Time::duration::zero() ? *landed > from : *landed < from;
  return moved
             ? landed
             : step_samples(times, from, by > Time::duration::zero() ? 1 : -1);
}

}  // namespace mov::view
