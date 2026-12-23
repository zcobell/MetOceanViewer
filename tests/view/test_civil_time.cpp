// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Range field's date fields (mov/view/civil_time.hpp): what is typed,
// read as a wall-clock time, and shown back.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <string>
#include <string_view>

#include "mov/view/civil_time.hpp"

namespace view = mov::view;
using std::chrono::December;
using std::chrono::February;
using std::chrono::hours;
using std::chrono::minutes;
using std::chrono::year;

namespace {

constexpr view::WallTime evening{.date = year{2026} / December / 19,
                                 .time_of_day = hours{21} + minutes{12}};
constexpr view::WallTime midnight{.date = year{2026} / December / 19,
                                  .time_of_day = minutes{0}};

}  // namespace

TEST_CASE("a typed time in the ISO form", "[view][civil_time]") {
  CHECK(view::parse_civil_time("2026-12-19 21:12") == evening);
  CHECK(view::parse_civil_time("2026-12-19T21:12") == evening);
  CHECK(view::parse_civil_time("  2026-12-19   21:12  ") == evening);
  CHECK(view::parse_civil_time("2026-12-19") == midnight);
  CHECK(view::parse_civil_time("2026-12-19 9:05") ==
        view::WallTime{.date = year{2026} / December / 19,
                       .time_of_day = hours{9} + minutes{5}});
}

TEST_CASE("a typed time with the month's name", "[view][civil_time]") {
  CHECK(view::parse_civil_time("Dec 19, 2026 21:12") == evening);
  CHECK(view::parse_civil_time("dec 19 2026 21:12") == evening);
  CHECK(view::parse_civil_time("December 19, 2026") == midnight);
  CHECK(view::parse_civil_time("DECEM 19, 2026") == midnight);
}

TEST_CASE("what is not a time", "[view][civil_time]") {
  for (const std::string_view text :
       {"", "   ", "2026-02-30", "2026-13-01", "2026-12-19 24:00",
        "2026-12-19 21:60", "2026-12-19 21", "2026-12-19 21:12 PM",
        "De 19, 2026", "Decembers 19, 2026", "Dec 2026", "Dec 19",
        "19 Dec 2026", "12/19/2026", "20261-12-19", "2026-12-19x",
        // A year of fewer than four digits is no year.
        "12-10-26", "26-12-19", "202-12-19", "Dec 19, 26", "Dec 19, 202",
        // "T" promises a time.
        "2026-12-19T", "2026-12-19T "}) {
    INFO("text: " << text);
    CHECK_FALSE(view::parse_civil_time(text).has_value());
  }
  // February 29th only in a leap year.
  CHECK(view::parse_civil_time("2028-02-29").transform([](const auto& civil) {
    return civil.date;
  }) == std::optional{year{2028} / February / 29});
}

TEST_CASE("a time as a field shows it, and back", "[view][civil_time]") {
  CHECK(view::format_civil_time(evening) == "Dec 19, 2026 21:12");
  CHECK(view::format_civil_time(midnight) == "Dec 19, 2026 00:00");
  // A year is always written in four digits.
  constexpr view::WallTime ancient{.date = year{987} / February / 1,
                                   .time_of_day = minutes{0}};
  CHECK(view::format_civil_time(ancient) == "Feb 1, 0987 00:00");
  for (const view::WallTime t : {evening, midnight, ancient}) {
    CHECK(view::parse_civil_time(view::format_civil_time(t)) == t);
  }
}
