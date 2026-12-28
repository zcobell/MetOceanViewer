// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// How far back each provider's data reach (mov/view/history_limit.hpp):
// the calendar's first day and the reason for the days before it.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <string_view>

#include "mov/core/station.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/history_limit.hpp"
#include "mov/view/network_table.hpp"

namespace view = mov::view;
using mov::core::provider::Coops;
using mov::core::provider::Ndbc;
using mov::core::provider::Usgs;
using std::chrono::days;
using std::chrono::sys_days;
using std::chrono::year;

namespace {

constexpr sys_days today{year{2026} / std::chrono::December / 22};

}  // namespace

TEST_CASE("each network has a history limit", "[view][history]") {
  STATIC_REQUIRE(view::history_limit(view::network_of<Coops>) ==
                 view::HistoryLimit{view::FullHistory{}});
  STATIC_REQUIRE(view::history_limit(view::network_of<Usgs>) ==
                 view::HistoryLimit{view::FullHistory{}});
  STATIC_REQUIRE(
      view::history_limit(view::network_of<Ndbc>) ==
      view::HistoryLimit{view::BeginsOn{
          .first = sys_days{year{1970} / std::chrono::January / 1}}});
}

TEST_CASE("the first day a range may start on", "[view][history]") {
  STATIC_REQUIRE(not view::earliest_day(view::FullHistory{}, today));
  STATIC_REQUIRE(view::earliest_day(view::KeepsDays{.days = days{31}}, today) ==
                 today - days{31});
  constexpr sys_days first{year{1970} / std::chrono::January / 1};
  STATIC_REQUIRE(view::earliest_day(view::BeginsOn{.first = first}, today) ==
                 first);
}

TEST_CASE("a day outside a station's days", "[view][history]") {
  constexpr sys_days first{year{1970} / std::chrono::January / 1};
  constexpr view::DayLimits ndbc{
      .earliest = first, .today = today, .horizon = view::Horizon::today};
  STATIC_REQUIRE(not view::day_problem(first, ndbc));
  STATIC_REQUIRE(not view::day_problem(today, ndbc));
  STATIC_REQUIRE(view::day_problem(first - days{1}, ndbc) ==
                 view::DayProblem::before_history);
  STATIC_REQUIRE(view::day_problem(today + days{1}, ndbc) ==
                 view::DayProblem::after_today);
  constexpr view::DayLimits whole{.earliest = std::nullopt,
                                  .today = today,
                                  .horizon = view::Horizon::today};
  STATIC_REQUIRE(not view::day_problem(first - days{36'500}, whole));
}

TEST_CASE("a product with predictions has days after today",
          "[view][history]") {
  // Decision 121: these four rows of the CO-OPS menu, and no other.
  constexpr std::array predicted{std::string_view{"Water level"},
                                 std::string_view{"Water level, hourly"},
                                 std::string_view{"Predicted only, 6 min"},
                                 std::string_view{"Predicted only, hourly"}};
  STATIC_REQUIRE(std::ranges::all_of(
      view::coops_product_menu, [&](const view::CoopsProductRow& row) {
        return view::includes_predictions(row.choice) ==
               std::ranges::contains(predicted, row.label);
      }));
  // To the same date two years on, so a mistyped year is refused.
  constexpr view::DayLimits open{.earliest = std::nullopt,
                                 .today = today,
                                 .horizon = view::Horizon::predictions};
  constexpr sys_days last{year{2028} / std::chrono::December / 22};
  STATIC_REQUIRE(view::latest_day(open) == last);
  STATIC_REQUIRE(not view::day_problem(today + days{1}, open));
  STATIC_REQUIRE(not view::day_problem(last, open));
  STATIC_REQUIRE(view::day_problem(last + days{1}, open) ==
                 view::DayProblem::after_predictions);
  // February 29 has no such date: the month's last day.
  STATIC_REQUIRE(
      view::latest_day(
          {.earliest = std::nullopt,
           .today = sys_days{year{2028} / std::chrono::February / 29},
           .horizon = view::Horizon::predictions}) ==
      sys_days{year{2030} / std::chrono::February / 28});
}

TEST_CASE("why the earlier days are disabled", "[view][history]") {
  CHECK(view::history_note("CO-OPS", view::FullHistory{}).empty());
  CHECK(view::history_note("PEGELONLINE", view::KeepsDays{.days = days{31}}) ==
        "PEGELONLINE keeps 31 days");
  CHECK(view::history_note(
            "NDBC",
            view::BeginsOn{.first = sys_days{year{1970} / std::chrono::January /
                                             1}}) == "NDBC data begin in 1970");
  CHECK(view::history_note(
            "X", view::BeginsOn{.first = sys_days{year{2001} /
                                                  std::chrono::March / 4}}) ==
        "X data begin on 2001-03-04");
}

TEST_CASE("the days that either of two stations can have data on",
          "[view][history]") {
  constexpr sys_days first{year{1970} / std::chrono::January / 1};
  constexpr view::DayLimits buoy{
      .earliest = first, .today = today, .horizon = view::Horizon::today};
  constexpr view::DayLimits month{.earliest = today - days{31},
                                  .today = today,
                                  .horizon = view::Horizon::predictions};
  constexpr view::DayLimits gauge{.earliest = std::nullopt,
                                  .today = today,
                                  .horizon = view::Horizon::today};
  // The longer history, and predictions when one has them.
  constexpr view::DayLimits both{
      .earliest = first, .today = today, .horizon = view::Horizon::predictions};
  STATIC_REQUIRE(view::either(buoy, month) == both);
  STATIC_REQUIRE(view::either(month, buoy) == both);
  // No first day at all wins.
  STATIC_REQUIRE(view::either(buoy, gauge) == gauge);
  STATIC_REQUIRE(view::either(gauge, buoy) == gauge);
  STATIC_REQUIRE(view::either(buoy, buoy) == buoy);
}
