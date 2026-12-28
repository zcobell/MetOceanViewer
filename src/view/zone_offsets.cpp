// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/zone_offsets.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/filter_map.hpp"
#include "mov/core/time.hpp"
#include "saturated.hpp"

namespace mov::view {

namespace {

using std::chrono::milliseconds;

[[nodiscard]] bool in_range(std::chrono::seconds offset) noexcept {
  return -max_zone_offset <= offset and offset <= max_zone_offset;
}

// The instant at which clocks set to `offset` read `l`, and the reverse.
// They saturate, and offsets are at most 26 h, so only a time within 26 h
// of Time's limits is not exact.
[[nodiscard]] core::Time instant_of(LocalTime l,
                                    std::chrono::seconds offset) noexcept {
  return core::Time{milliseconds{detail::saturated_sum(
      l.time_since_epoch().count(), -milliseconds{offset}.count())}};
}
[[nodiscard]] LocalTime reading_of(core::Time t,
                                   std::chrono::seconds offset) noexcept {
  return LocalTime{milliseconds{detail::saturated_sum(
      t.time_since_epoch().count(), milliseconds{offset}.count())}};
}

// What is wrong with transitions over `covered`, which may hold one at
// either end.
[[nodiscard]] std::optional<ZoneError> fault_in(
    core::TimeRange covered, const std::vector<Transition>& transitions) {
  if (transitions.size() > max_zone_transitions) {
    return ZoneError::too_many;
  }
  if (std::ranges::adjacent_find(transitions, std::ranges::greater_equal{},
                                 &Transition::at) != transitions.end()) {
    return ZoneError::unsorted;
  }
  if (not transitions.empty() and (transitions.front().at < covered.begin() or
                                   covered.end() < transitions.back().at)) {
    return ZoneError::outside_span;
  }
  if (not std::ranges::all_of(transitions, [](const Transition& t) {
        return in_range(t.clock.offset);
      })) {
    return ZoneError::offset_out_of_range;
  }
  return std::nullopt;
}

}  // namespace

std::expected<ZoneOffsets, ZoneError> ZoneOffsets::make(
    core::TimeRange covered, ClockSetting initial,
    std::vector<Transition> transitions) {
  if (not in_range(initial.offset)) {
    return std::unexpected{ZoneError::offset_out_of_range};
  }
  if (const auto fault = fault_in(covered, transitions)) {
    return std::unexpected{*fault};
  }
  if (not transitions.empty() and transitions.back().at == covered.end()) {
    transitions.pop_back();
  }
  if (not transitions.empty() and transitions.front().at == covered.begin()) {
    initial = std::move(transitions.front().clock);
    transitions.erase(transitions.begin());
  }
  // Drop the transitions that change nothing: those to the initial setting
  // before the first change, then all but the first of each run of equals.
  const auto change = std::ranges::find_if(
      transitions, [&initial](const ClockSetting& c) { return c != initial; },
      &Transition::clock);
  transitions.erase(transitions.begin(), change);
  const auto repeats = std::ranges::unique(transitions, std::ranges::equal_to{},
                                           &Transition::clock);
  transitions.erase(repeats.begin(), repeats.end());
  return ZoneOffsets{covered, std::move(initial), std::move(transitions)};
}

ZoneOffsets ZoneOffsets::utc() {
  return ZoneOffsets{
      *core::TimeRange::make(core::Time::min(), core::Time::max()),
      ClockSetting{.offset = std::chrono::seconds{0}, .abbreviation = "UTC"},
      {}};
}

std::size_t ZoneOffsets::period_at(core::Time t) const noexcept {
  return static_cast<std::size_t>(std::ranges::distance(
      transitions_.begin(),
      std::ranges::upper_bound(transitions_, t, std::ranges::less{},
                               &Transition::at)));
}

const ClockSetting& ZoneOffsets::clock_of(std::size_t period) const noexcept {
  return period == 0 ? initial_ : transitions_[period - 1].clock;
}

std::span<const Transition> ZoneOffsets::changes_inside(
    core::TimeRange span) const noexcept {
  const auto first = std::ranges::upper_bound(
      transitions_, span.begin(), std::ranges::less{}, &Transition::at);
  return {first,
          std::ranges::lower_bound(first, transitions_.end(), span.end(),
                                   std::ranges::less{}, &Transition::at)};
}

const ClockSetting& ZoneOffsets::clock_at(core::Time t) const noexcept {
  return clock_of(period_at(t));
}

LocalTime ZoneOffsets::local(core::Time t) const noexcept {
  return reading_of(t, clock_at(t).offset);
}

std::optional<core::Time> ZoneOffsets::reading_in(std::size_t period,
                                                  LocalTime from,
                                                  LocalTime to) const noexcept {
  const std::chrono::seconds offset = clock_of(period).offset;
  const core::Time start = instant_of(from, offset);
  const core::Time t =
      period == 0 ? start : std::max(start, transitions_[period - 1].at);
  const bool ended =
      period < transitions_.size() and transitions_[period].at <= t;
  // Read back, as t may be the period's start or a saturated time.
  const LocalTime read = reading_of(t, offset);
  return not ended and from <= read and read <= to ? std::optional{t}
                                                   : std::nullopt;
}

std::ranges::iota_view<std::size_t, std::size_t> ZoneOffsets::periods_near(
    LocalTime from, LocalTime to) const noexcept {
  return std::views::iota(period_at(instant_of(from, max_zone_offset)),
                          period_at(instant_of(to, -max_zone_offset)) + 1);
}

template <std::ranges::input_range Periods>
std::optional<core::Time> ZoneOffsets::reading_among(
    Periods periods, LocalTime from, LocalTime to) const noexcept {
  for (const std::size_t period : periods) {
    if (const auto reading = reading_in(period, from, to)) {
      return reading;
    }
  }
  return std::nullopt;
}

LocalInstants ZoneOffsets::instants(LocalTime l) const noexcept {
  const auto near = periods_near(l, l);
  const std::optional<core::Time> earlier = reading_among(near, l, l);
  if (not earlier) {
    // Clocks skip a local time only by being set past it, so some instant
    // reads a later one, except within 26 h of Time's end.
    return Nonexistent{.next_valid =
                           reading_among(periods_near(l, LocalTime::max()), l,
                                         LocalTime::max())
                               .value_or(core::Time::max())};
  }
  const core::Time later =
      reading_among(near | std::views::reverse, l, l).value_or(*earlier);
  if (later == *earlier) {
    return Unique{.at = later};
  }
  return Ambiguous{.earlier = *earlier, .later = later};
}

bool ZoneOffsets::names_tell_apart(LocalTime l) const {
  auto names = core::filter_map(periods_near(l, l), [&](std::size_t period) {
    return reading_in(period, l, l).transform([&](core::Time) {
      return std::string_view{clock_of(period).abbreviation};
    });
  });
  std::ranges::sort(names);
  return std::ranges::adjacent_find(names) == names.end() and
         std::ranges::none_of(names, &std::string_view::empty);
}

std::optional<core::Time> ZoneOffsets::first_instant(
    std::chrono::local_days day) const noexcept {
  // A local_days can lie far past LocalTime where days are 64-bit. The two
  // limits fall inside a day each, `whole` days from the epoch.
  constexpr std::int64_t whole =
      LocalTime::max().time_since_epoch() / std::chrono::hours{24};
  const std::int64_t number = day.time_since_epoch().count();
  if (number < -whole or whole <= number) {
    return std::nullopt;
  }
  const LocalTime midnight{day};
  const LocalTime last = midnight + (std::chrono::hours{24} - milliseconds{1});
  return reading_among(periods_near(midnight, last), midnight, last);
}

}  // namespace mov::view
