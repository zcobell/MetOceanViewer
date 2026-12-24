// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Zone tables typed from the tz database (2025), for the tests of
// ZoneOffsets and time_ticks. Offsets are east of UTC.

#pragma once

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>
#include <utility>
#include <vector>

#include "mov/core/time.hpp"
#include "mov/view/zone_offsets.hpp"

namespace mov::test::view {

/// A UTC instant. Summed in core::Time's 64-bit milliseconds: MSVC's hours
/// and minutes have a 32-bit rep, which year 32767 overflows.
[[nodiscard]] constexpr core::Time utc(int year, unsigned month, unsigned day,
                                       int hour = 0, int minute = 0,
                                       int second = 0) {
  using namespace std::chrono;
  return core::Time{
             sys_days{std::chrono::year{year} / std::chrono::month{month} /
                      std::chrono::day{day}}} +
         hours{hour} + minutes{minute} + seconds{second};
}

/// What a clock reads.
[[nodiscard]] constexpr mov::view::LocalTime wall(int year, unsigned month,
                                                  unsigned day, int hour = 0,
                                                  int minute = 0,
                                                  int second = 0) {
  return mov::view::LocalTime{
      utc(year, month, day, hour, minute, second).time_since_epoch()};
}

[[nodiscard]] inline core::TimeRange range(core::Time begin, core::Time end) {
  const auto r = core::TimeRange::make(begin, end);
  REQUIRE(r.has_value());
  return *r;
}

[[nodiscard]] inline mov::view::ClockSetting clock(std::chrono::seconds offset,
                                                   std::string abbreviation) {
  return {.offset = offset, .abbreviation = std::move(abbreviation)};
}

[[nodiscard]] inline mov::view::ZoneOffsets table(
    core::TimeRange covered, mov::view::ClockSetting initial,
    std::vector<mov::view::Transition> transitions) {
  auto made = mov::view::ZoneOffsets::make(covered, std::move(initial),
                                           std::move(transitions));
  REQUIRE(made.has_value());
  return *std::move(made);
}

[[nodiscard]] inline core::TimeRange year_2024() {
  return range(utc(2024, 1, 1), utc(2025, 1, 1));
}

/// CST; CDT from March 10 02:00 to November 3 02:00.
[[nodiscard]] inline mov::view::ZoneOffsets chicago_2024() {
  using std::chrono::hours;
  return table(year_2024(), clock(hours{-6}, "CST"),
               {{.at = utc(2024, 3, 10, 8), .clock = clock(hours{-5}, "CDT")},
                {.at = utc(2024, 11, 3, 7), .clock = clock(hours{-6}, "CST")}});
}

/// Midnight of April 7 falls back to 23:00; midnight of September 8 springs
/// forward to 01:00.
[[nodiscard]] inline mov::view::ZoneOffsets santiago_2024() {
  using std::chrono::hours;
  return table(year_2024(), clock(hours{-3}, "-03"),
               {{.at = utc(2024, 4, 7, 3), .clock = clock(hours{-4}, "-04")},
                {.at = utc(2024, 9, 8, 4), .clock = clock(hours{-3}, "-03")}});
}

/// 01:00 of November 3 falls back to midnight.
[[nodiscard]] inline mov::view::ZoneOffsets havana_2024() {
  using std::chrono::hours;
  return table(year_2024(), clock(hours{-5}, "CST"),
               {{.at = utc(2024, 3, 10, 5), .clock = clock(hours{-4}, "CDT")},
                {.at = utc(2024, 11, 3, 5), .clock = clock(hours{-5}, "CST")}});
}

/// 00:01 of October 29 falls back to 23:01 of the 28th.
[[nodiscard]] inline mov::view::ZoneOffsets st_johns_2006() {
  using std::chrono::minutes;
  return table(
      range(utc(2006, 6, 1), utc(2007, 1, 1)), clock(minutes{-150}, "NDT"),
      {{.at = utc(2006, 10, 29, 2, 31), .clock = clock(minutes{-210}, "NST")}});
}

/// Half an hour of daylight saving: 02:00 falls back to 01:30 on April 7
/// and springs forward to 02:30 on October 6.
[[nodiscard]] inline mov::view::ZoneOffsets lord_howe_2024() {
  using std::chrono::hours;
  using std::chrono::minutes;
  return table(
      year_2024(), clock(hours{11}, "+11"),
      {{.at = utc(2024, 4, 6, 15), .clock = clock(minutes{630}, "+1030")},
       {.at = utc(2024, 10, 5, 15, 30), .clock = clock(hours{11}, "+11")}});
}

/// +05:30 until 1986, then +05:45.
[[nodiscard]] inline mov::view::ZoneOffsets kathmandu() {
  using std::chrono::minutes;
  return table(range(utc(1985, 1, 1), utc(2025, 1, 1)),
               clock(minutes{330}, "+0530"),
               {{.at = utc(1985, 12, 31, 18, 30),
                 .clock = clock(minutes{345}, "+0545")}});
}

/// -0:44:30 until midnight of 1972-01-07, which became 00:44:30.
[[nodiscard]] inline mov::view::ZoneOffsets monrovia() {
  using std::chrono::seconds;
  return table(
      range(utc(1971, 1, 1), utc(1973, 1, 1)), clock(seconds{-2670}, "MMT"),
      {{.at = utc(1972, 1, 7, 0, 44, 30), .clock = clock(seconds{0}, "GMT")}});
}

/// Skipped 2011-12-30 whole.
[[nodiscard]] inline mov::view::ZoneOffsets apia_2011() {
  using std::chrono::hours;
  return table(
      range(utc(2011, 6, 1), utc(2012, 3, 1)), clock(hours{-11}, "-11"),
      {{.at = utc(2011, 9, 24, 14), .clock = clock(hours{-10}, "-10")},
       {.at = utc(2011, 12, 30, 10), .clock = clock(hours{14}, "+14")}});
}

/// Fell back 23 hours: most of 1969-09-30 happened twice.
[[nodiscard]] inline mov::view::ZoneOffsets kwajalein_1969() {
  using std::chrono::hours;
  return table(
      range(utc(1969, 1, 1), utc(1970, 1, 1)), clock(hours{11}, "+11"),
      {{.at = utc(1969, 9, 30, 13), .clock = clock(hours{-12}, "-12")}});
}

/// 23:30 of March 30 sprang forward to 00:30 of the 31st.
[[nodiscard]] inline mov::view::ZoneOffsets toronto_1919() {
  using std::chrono::hours;
  return table(
      range(utc(1919, 1, 1), utc(1919, 7, 1)), clock(hours{-5}, "EST"),
      {{.at = utc(1919, 3, 31, 4, 30), .clock = clock(hours{-4}, "EDT")}});
}

/// 02:00 of October 26 fell back to 01:00, and both are Moscow's MSK.
[[nodiscard]] inline mov::view::ZoneOffsets moscow_2014() {
  using std::chrono::hours;
  return table(
      range(utc(2014, 1, 1), utc(2015, 1, 1)), clock(hours{4}, "MSK"),
      {{.at = utc(2014, 10, 25, 22), .clock = clock(hours{3}, "MSK")}});
}

/// Midnight of August 15 fell back to 23:30 of the 14th, both KST.
[[nodiscard]] inline mov::view::ZoneOffsets pyongyang_2015() {
  using std::chrono::hours;
  using std::chrono::minutes;
  return table(
      range(utc(2015, 1, 1), utc(2016, 1, 1)), clock(hours{9}, "KST"),
      {{.at = utc(2015, 8, 14, 15), .clock = clock(minutes{510}, "KST")}});
}

}  // namespace mov::test::view
