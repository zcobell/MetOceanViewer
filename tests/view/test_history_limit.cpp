// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// How far back each provider's data reach (mov/view/history_limit.hpp):
// the calendar's first day and the reason for the days before it.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <variant>

#include "mov/core/station.hpp"
#include "mov/view/history_limit.hpp"

namespace view = mov::view;
using mov::core::DataSource;
using std::chrono::days;
using std::chrono::sys_days;
using std::chrono::year;

namespace {

constexpr sys_days today{year{2026} / std::chrono::December / 22};

}  // namespace

TEST_CASE("each catalog provider has a history limit", "[view][history]") {
  STATIC_REQUIRE(view::history_limit(DataSource::noaa_coops) ==
                 view::HistoryLimit{view::FullHistory{}});
  STATIC_REQUIRE(view::history_limit(DataSource::usgs) ==
                 view::HistoryLimit{view::FullHistory{}});
  STATIC_REQUIRE(
      view::history_limit(DataSource::ndbc) ==
      view::HistoryLimit{view::BeginsOn{
          .first = sys_days{year{1970} / std::chrono::January / 1}}});
  // A project file is no catalog provider.
  STATIC_REQUIRE(not view::history_limit(DataSource::user).has_value());
}

TEST_CASE("the first day a range may start on", "[view][history]") {
  STATIC_REQUIRE(not view::earliest_day(view::FullHistory{}, today));
  STATIC_REQUIRE(view::earliest_day(view::KeepsDays{.days = days{31}}, today) ==
                 today - days{31});
  constexpr sys_days first{year{1970} / std::chrono::January / 1};
  STATIC_REQUIRE(view::earliest_day(view::BeginsOn{.first = first}, today) ==
                 first);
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
