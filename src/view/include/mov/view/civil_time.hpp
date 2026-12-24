// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <optional>
#include <string>
#include <string_view>

/// A date and a time of day on a wall clock, with no zone: what the Range
/// field's From and To fields hold (docs/gui-design.md section 4.7). The
/// app places it in the display zone. (io's CivilTime is a file's UTC
/// fields; this one is what a person types.)
namespace mov::view {

struct WallTime {
  std::chrono::year_month_day date;
  /// Minutes since midnight, [0, 24 h).
  std::chrono::minutes time_of_day;
  friend constexpr bool operator==(const WallTime&, const WallTime&) = default;
};

/// The time typed in a date field, or nullopt when it is none. Accepted,
/// spaces around and between the parts free, the month's name in English
/// and any case, the time optional (midnight):
/// - "2026-12-19 21:12", "2026-12-19T21:12", "2026-12-19";
/// - "Dec 19, 2026 21:12", "Dec 19 2026 21:12", "December 19, 2026".
/// The year has four digits ("26" is no year), the date must exist (no
/// Feb 30), the time be within the day, and "T" be followed by one.
[[nodiscard]] std::optional<WallTime> parse_civil_time(std::string_view text);

/// The time as a date field shows it: "Dec 19, 2026 21:12", which
/// parse_civil_time reads back.
[[nodiscard]] std::string format_civil_time(const WallTime& time);

}  // namespace mov::view
