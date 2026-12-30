// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <ranges>
#include <string_view>
#include <utility>

#include "mov/core/enum_table.hpp"

namespace mov::view {

/// The units in which a shift in time is entered and told (decision 155).
enum class TimeUnit : std::uint8_t { second, minute, hour, day };

/// One unit's row: its symbol and its length.
struct TimeUnitInfo {
  TimeUnit unit;
  std::string_view symbol;
  std::chrono::milliseconds length;
};

/// One row per unit, in enumerator order, the shortest first.
inline constexpr std::array time_unit_table{
    TimeUnitInfo{.unit = TimeUnit::second,
                 .symbol = "s",
                 .length = std::chrono::seconds{1}},
    TimeUnitInfo{.unit = TimeUnit::minute,
                 .symbol = "min",
                 .length = std::chrono::minutes{1}},
    TimeUnitInfo{
        .unit = TimeUnit::hour, .symbol = "h", .length = std::chrono::hours{1}},
    TimeUnitInfo{
        .unit = TimeUnit::day, .symbol = "d", .length = std::chrono::days{1}}};
static_assert(core::indexed_by_enumerator(time_unit_table,
                                          &TimeUnitInfo::unit));
static_assert(time_unit_table.back().unit == TimeUnit::day);

[[nodiscard]] constexpr const TimeUnitInfo& info(TimeUnit unit) noexcept {
  return time_unit_table[std::to_underlying(unit)];
}

/// "90 min": a length of time as a number of one unit.
struct TimeAmount {
  double count;
  TimeUnit unit;
  friend constexpr bool operator==(TimeAmount, TimeAmount) = default;
};

/// `time` in the longest unit in which it is a whole number: 90 min, 1 h, 2 d,
/// 30 s. In seconds when there is none, 4.5 s: three decimals of them are every
/// millisecond. No time at all is 0 h, the unit an empty field starts with.
[[nodiscard]] constexpr TimeAmount amount_of(
    std::chrono::milliseconds time) noexcept {
  using std::chrono::milliseconds;
  if (time == milliseconds{0}) {
    return {.count = 0.0, .unit = TimeUnit::hour};
  }
  const auto longest_first = time_unit_table | std::views::reverse;
  const auto whole = std::ranges::find_if(
      longest_first, [time](const TimeUnitInfo& candidate) {
        return time % candidate.length == milliseconds{0};
      });
  const TimeUnitInfo& told =
      whole != longest_first.end() ? *whole : info(TimeUnit::second);
  return {.count = static_cast<double>(time.count()) /
                   static_cast<double>(told.length.count()),
          .unit = told.unit};
}

}  // namespace mov::view
