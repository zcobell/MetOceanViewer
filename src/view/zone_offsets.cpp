// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/zone_offsets.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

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

std::optional<core::Time> ZoneOffsets::first_reading(
    LocalTime from, LocalTime to) const noexcept {
  const auto periods = periods_near(from, to);
  const auto it =
      std::ranges::find_if(periods, [&](std::size_t period) noexcept {
        return this->reading_in(period, from, to).has_value();
      });
  return it != periods.end() ? reading_in(*it, from, to) : std::nullopt;
}

LocalInstants ZoneOffsets::instants(LocalTime l) const noexcept {
  const std::optional<core::Time> earlier = first_reading(l, l);
  if (not earlier) {
    // Clocks skip a local time only by being set past it, so some instant
    // reads a later one, except within 26 h of Time's end.
    return Nonexistent{
        .next_valid =
            first_reading(l, LocalTime::max()).value_or(core::Time::max())};
  }
  const auto backwards = periods_near(l, l) | std::views::reverse;
  const auto last =
      std::ranges::find_if(backwards, [&](std::size_t period) noexcept {
        return this->reading_in(period, l, l).has_value();
      });
  const core::Time later = last != backwards.end()
                               ? reading_in(*last, l, l).value_or(*earlier)
                               : *earlier;
  if (later == *earlier) {
    return Unique{.at = later};
  }
  return Ambiguous{.earlier = *earlier, .later = later};
}

std::optional<core::Time> ZoneOffsets::first_instant(
    std::chrono::local_days day) const noexcept {
  // In 64-bit milliseconds: the day after the last local_days overflows.
  const LocalTime midnight{day};
  return first_reading(midnight,
                       midnight + std::chrono::hours{24} - milliseconds{1});
}

std::expected<ZoneOffsets, ZoneMergeError> ZoneOffsets::merge(
    const ZoneOffsets& other) const {
  const bool ordered = covered_.begin() <= other.covered_.begin();
  const ZoneOffsets& early = ordered ? *this : other;
  const ZoneOffsets& late = ordered ? other : *this;
  const auto shared = core::TimeRange::make(
      late.covered_.begin(),
      std::min(early.covered_.end(), late.covered_.end()));
  if (not shared) {
    return std::unexpected{ZoneMergeError::disjoint};
  }
  // The transitions strictly inside the shared span: one at its start is
  // compared as the setting there.
  const auto inside = [&shared](const ZoneOffsets& zone) {
    return std::ranges::subrange(
        std::ranges::upper_bound(zone.transitions_, shared->begin(),
                                 std::ranges::less{}, &Transition::at),
        std::ranges::lower_bound(zone.transitions_, shared->end(),
                                 std::ranges::less{}, &Transition::at));
  };
  if (early.clock_at(shared->begin()) != late.clock_at(shared->begin()) or
      not std::ranges::equal(inside(early), inside(late))) {
    return std::unexpected{ZoneMergeError::conflict};
  }
  if (late.covered_.end() <= early.covered_.end()) {
    return early;
  }
  // `late` alone knows what follows early's end.
  const auto rest = std::ranges::subrange(
      std::ranges::lower_bound(late.transitions_, early.covered_.end(),
                               std::ranges::less{}, &Transition::at),
      late.transitions_.end());
  if (early.transitions_.size() + rest.size() > max_zone_transitions) {
    return std::unexpected{ZoneMergeError::too_many};
  }
  std::vector<Transition> joined;
  joined.reserve(early.transitions_.size() + rest.size());
  std::ranges::copy(early.transitions_, std::back_inserter(joined));
  std::ranges::copy(rest, std::back_inserter(joined));
  return ZoneOffsets{
      *core::TimeRange::make(early.covered_.begin(), late.covered_.end()),
      early.initial_, std::move(joined)};
}

}  // namespace mov::view
