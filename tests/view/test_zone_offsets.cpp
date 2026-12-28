// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The zone table (docs/chart-design.md section 5.5): what make accepts,
// and both directions of the conversion around every kind of transition.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <utility>
#include <vector>

#include "mov/core/time.hpp"
#include "mov/view/zone_offsets.hpp"
#include "time_ticks_support.hpp"
#include "zone_tables.hpp"

// CHECK((a == b)) for TimeRanges: Catch2 would print one as a container.
namespace {

namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;
using mov::test::view::apia_2011;
using mov::test::view::chicago_2024;
using mov::test::view::clock;
using mov::test::view::havana_2024;
using mov::test::view::kathmandu;
using mov::test::view::kwajalein_1969;
using mov::test::view::lord_howe_2024;
using mov::test::view::monrovia;
using mov::test::view::moscow_2014;
using mov::test::view::nothing_wrong;
using mov::test::view::pyongyang_2015;
using mov::test::view::range;
using mov::test::view::santiago_2024;
using mov::test::view::table;
using mov::test::view::utc;
using mov::test::view::wall;
using mov::test::view::year_2024;
using view::Ambiguous;
using view::LocalInstants;
using view::LocalTime;
using view::Nonexistent;
using view::Transition;
using view::Unique;
using view::ZoneError;
using view::ZoneOffsets;

constexpr std::chrono::milliseconds one_ms{1};

std::optional<ZoneError> refusal(view::ClockSetting initial,
                                 std::vector<Transition> transitions) {
  const auto made = ZoneOffsets::make(year_2024(), std::move(initial),
                                      std::move(transitions));
  return made ? std::nullopt : std::optional{made.error()};
}

Transition change(core::Time at, std::chrono::seconds offset,
                  const char* abbreviation) {
  return {.at = at, .clock = clock(offset, abbreviation)};
}

std::chrono::local_days local_day(int y, unsigned m, unsigned d) {
  return std::chrono::floor<std::chrono::days>(wall(y, m, d));
}

}  // namespace

TEST_CASE("a zone table refuses what it cannot hold", "[view][zone_offsets]") {
  const core::Time spring = utc(2024, 3, 10, 8);
  const core::Time autumn = utc(2024, 11, 3, 7);
  CHECK(refusal(clock(-6h, "CST"),
                {change(autumn, -6h, "CST"), change(spring, -5h, "CDT")}) ==
        ZoneError::unsorted);
  // Two settings at one instant.
  CHECK(refusal(clock(-6h, "CST"),
                {change(spring, -5h, "CDT"), change(spring, -4h, "EDT")}) ==
        ZoneError::unsorted);
  CHECK(refusal(clock(-6h, "CST"), {change(utc(2023, 11, 5, 7), -6h, "CST")}) ==
        ZoneError::outside_span);
  CHECK(refusal(clock(-6h, "CST"), {change(utc(2025, 3, 9, 8), -5h, "CDT")}) ==
        ZoneError::outside_span);
  CHECK(refusal(clock(26h + 1s, "X"), {}) == ZoneError::offset_out_of_range);
  CHECK(refusal(clock(-26h - 1s, "X"), {}) == ZoneError::offset_out_of_range);
  CHECK(refusal(clock(0s, "UTC"), {change(spring, 27h, "X")}) ==
        ZoneError::offset_out_of_range);
  CHECK(refusal(clock(std::chrono::seconds::min(), "X"), {}) ==
        ZoneError::offset_out_of_range);
  CHECK(refusal(clock(std::chrono::seconds::max(), "X"), {}) ==
        ZoneError::offset_out_of_range);
  CHECK_FALSE(refusal(clock(26h, "X"), {change(spring, -26h, "Y")}));
}

TEST_CASE("a zone table holds at most max_zone_transitions",
          "[view][zone_offsets]") {
  const auto alternating = [](std::size_t n) {
    std::vector<Transition> out;
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
      out.push_back(change(
          utc(2024, 1, 1) + std::chrono::seconds{static_cast<int>(i) + 1},
          i % 2 == 0 ? 1h : 0h, "X"));
    }
    return out;
  };
  CHECK_FALSE(refusal(clock(0s, "X"), alternating(view::max_zone_transitions)));
  CHECK(refusal(clock(0s, "X"), alternating(view::max_zone_transitions + 1)) ==
        ZoneError::too_many);
}

TEST_CASE("a zone table keeps only the changes inside its span",
          "[view][zone_offsets]") {
  const core::Time spring = utc(2024, 3, 10, 8);
  // A transition to the setting in force says nothing.
  CHECK(table(year_2024(), clock(-6h, "CST"),
              {change(utc(2024, 2, 1), -6h, "CST"), change(spring, -5h, "CDT"),
               change(utc(2024, 5, 1), -5h, "CDT")}) ==
        table(year_2024(), clock(-6h, "CST"), {change(spring, -5h, "CDT")}));
  // Another abbreviation at the same offset does (Regina's CST beside CDT).
  CHECK(table(year_2024(), clock(-6h, "MDT"), {change(spring, -6h, "CST")})
            .transitions()
            .size() == 1);
  // One at the start is the initial setting; one at the end is past it.
  CHECK(table(year_2024(), clock(-6h, "CST"),
              {change(utc(2024, 1, 1), -5h, "CDT"),
               change(utc(2025, 1, 1), -6h, "CST")}) ==
        table(year_2024(), clock(-5h, "CDT"), {}));
}

TEST_CASE("a zone table gives the changes strictly inside a span",
          "[view][zone_offsets]") {
  const ZoneOffsets zone = chicago_2024();
  const core::Time spring = utc(2024, 3, 10, 8);
  const core::Time autumn = utc(2024, 11, 3, 7);
  CHECK(zone.changes_inside(year_2024()).size() == 2);
  CHECK(zone.changes_inside(range(spring, autumn)).empty());
  const auto one = zone.changes_inside(range(spring - one_ms, autumn));
  REQUIRE(one.size() == 1);
  CHECK(one.front().at == spring);
  CHECK(zone.changes_inside(range(spring, autumn + one_ms)).size() == 1);
  CHECK(zone.changes_inside(range(spring, spring + one_ms)).empty());
}

TEST_CASE("clocks read the offset in force", "[view][zone_offsets]") {
  const ZoneOffsets zone = chicago_2024();
  CHECK((zone.covers() == year_2024()));
  const core::Time spring = utc(2024, 3, 10, 8);
  CHECK(zone.clock_at(spring - one_ms) == clock(-6h, "CST"));
  CHECK(zone.clock_at(spring) == clock(-5h, "CDT"));
  CHECK(zone.local(spring - one_ms) == wall(2024, 3, 10, 2) - one_ms);
  CHECK(zone.local(spring) == wall(2024, 3, 10, 3));
  // Outside the span the nearest setting holds.
  CHECK(zone.clock_at(utc(1990, 7, 1)) == clock(-6h, "CST"));
  CHECK(zone.clock_at(utc(2030, 7, 1)) == clock(-6h, "CST"));

  CHECK(monrovia().local(utc(1971, 6, 1)) == wall(1971, 5, 31, 23, 15, 30));
  CHECK(kathmandu().local(utc(2024, 1, 1)) == wall(2024, 1, 1, 5, 45));
  CHECK(ZoneOffsets::utc().local(spring) == wall(2024, 3, 10, 8));
  CHECK(ZoneOffsets::utc().clock_at(spring) == clock(0s, "UTC"));
}

TEST_CASE("a local time maps back to its instants", "[view][zone_offsets]") {
  const ZoneOffsets zone = chicago_2024();
  const core::Time spring = utc(2024, 3, 10, 8);
  const core::Time autumn = utc(2024, 11, 3, 7);
  CHECK(zone.instants(wall(2024, 7, 4, 12)) ==
        LocalInstants{Unique{utc(2024, 7, 4, 17)}});

  // 02:00 to 03:00 was skipped: its first millisecond and its last are, the
  // ones around them are not.
  CHECK(zone.instants(wall(2024, 3, 10, 2) - one_ms) ==
        LocalInstants{Unique{spring - one_ms}});
  CHECK(zone.instants(wall(2024, 3, 10, 2)) ==
        LocalInstants{Nonexistent{spring}});
  CHECK(zone.instants(wall(2024, 3, 10, 3) - one_ms) ==
        LocalInstants{Nonexistent{spring}});
  CHECK(zone.instants(wall(2024, 3, 10, 3)) == LocalInstants{Unique{spring}});

  // 01:00 to 02:00 happened twice.
  CHECK(zone.instants(wall(2024, 11, 3, 1) - one_ms) ==
        LocalInstants{Unique{autumn - 1h - one_ms}});
  CHECK(zone.instants(wall(2024, 11, 3, 1)) ==
        LocalInstants{Ambiguous{.earlier = autumn - 1h, .later = autumn}});
  CHECK(zone.instants(wall(2024, 11, 3, 2) - one_ms) ==
        LocalInstants{Ambiguous{.earlier = autumn - one_ms,
                                .later = autumn + 1h - one_ms}});
  CHECK(zone.instants(wall(2024, 11, 3, 2)) ==
        LocalInstants{Unique{autumn + 1h}});

  // Half an hour of daylight saving.
  CHECK(lord_howe_2024().instants(wall(2024, 4, 7, 1, 30)) ==
        LocalInstants{Ambiguous{.earlier = utc(2024, 4, 6, 14, 30),
                                .later = utc(2024, 4, 6, 15)}});
  CHECK(lord_howe_2024().instants(wall(2024, 10, 6, 2, 15)) ==
        LocalInstants{Nonexistent{utc(2024, 10, 5, 15, 30)}});
  // A whole day skipped, and most of one repeated.
  CHECK(apia_2011().instants(wall(2011, 12, 30, 12)) ==
        LocalInstants{Nonexistent{utc(2011, 12, 30, 10)}});
  CHECK(kwajalein_1969().instants(wall(1969, 9, 30, 12)) ==
        LocalInstants{Ambiguous{.earlier = utc(1969, 9, 30, 1),
                                .later = utc(1969, 10, 1, 0)}});
}

TEST_CASE("a local time read three times gives its first and last instant",
          "[view][zone_offsets]") {
  const core::Time t = utc(2024, 6, 1, 12);
  const ZoneOffsets zone =
      table(year_2024(), clock(0h, "A"),
            {change(t, -1h, "B"), change(t + 30min, -2h, "C")});
  // 11:15 is read at 11:15 (A), at 12:15 (B) and at 13:15 (C).
  CHECK(zone.instants(wall(2024, 6, 1, 11, 15)) ==
        LocalInstants{Ambiguous{.earlier = utc(2024, 6, 1, 11, 15),
                                .later = utc(2024, 6, 1, 13, 15)}});
}

TEST_CASE("abbreviations tell a repeated time apart when they differ",
          "[view][zone_offsets]") {
  CHECK(chicago_2024().names_tell_apart(wall(2024, 11, 3, 1)));
  CHECK(chicago_2024().names_tell_apart(wall(2024, 7, 4, 12)));
  CHECK_FALSE(moscow_2014().names_tell_apart(wall(2014, 10, 26, 1)));
  CHECK_FALSE(pyongyang_2015().names_tell_apart(wall(2015, 8, 14, 23, 30)));
  // Read once, so one name is enough.
  CHECK(moscow_2014().names_tell_apart(wall(2014, 10, 26, 2)));

  const core::Time t = utc(2024, 6, 1, 12);
  const auto thrice = [t](const char* second, const char* third) {
    return table(year_2024(), clock(0h, "A"),
                 {change(t, -1h, second), change(t + 30min, -2h, third)});
  };
  const LocalTime l = wall(2024, 6, 1, 11, 15);
  CHECK(thrice("B", "C").names_tell_apart(l));
  CHECK_FALSE(thrice("A", "B").names_tell_apart(l));
  CHECK_FALSE(thrice("B", "A").names_tell_apart(l));
  CHECK_FALSE(thrice("B", "").names_tell_apart(l));
}

TEST_CASE("a day starts at midnight or the first time after it",
          "[view][zone_offsets]") {
  CHECK(chicago_2024().first_instant(local_day(2024, 7, 4)) ==
        utc(2024, 7, 4, 5));
  CHECK(santiago_2024().first_instant(local_day(2024, 9, 8)) ==
        utc(2024, 9, 8, 4));
  // Midnight happened twice: the first.
  CHECK(havana_2024().first_instant(local_day(2024, 11, 3)) ==
        utc(2024, 11, 3, 4));
  CHECK(monrovia().first_instant(local_day(1972, 1, 7)) ==
        utc(1972, 1, 7, 0, 44, 30));
  CHECK_FALSE(apia_2011().first_instant(local_day(2011, 12, 30)));
  CHECK(apia_2011().first_instant(local_day(2011, 12, 31)) ==
        utc(2011, 12, 30, 10));
}

TEST_CASE("a zone table is total at Time's limits", "[view][zone_offsets]") {
  const auto all = range(core::Time::min(), core::Time::max());
  const ZoneOffsets east = table(all, clock(14h, "+14"), {});
  const ZoneOffsets west = table(all, clock(-12h, "-12"), {});
  CHECK(east.local(core::Time::max()) == LocalTime::max());
  CHECK(east.local(core::Time::min()) == LocalTime::min() + 14h);
  CHECK(west.local(core::Time::min()) == LocalTime::min());
  // Local times no instant reaches.
  CHECK(east.instants(LocalTime::min()) ==
        LocalInstants{Nonexistent{core::Time::min()}});
  CHECK(west.instants(LocalTime::max()) ==
        LocalInstants{Nonexistent{core::Time::max()}});
  CHECK(east.instants(LocalTime::min() + 14h) ==
        LocalInstants{Unique{core::Time::min()}});
  CHECK((ZoneOffsets::utc().covers() == all));
}

TEST_CASE("a day cut by LocalTime's limits has no first instant",
          "[view][zone_offsets]") {
  const ZoneOffsets zone = ZoneOffsets::utc();
  using std::chrono::days;
  using std::chrono::local_days;
  if constexpr (sizeof(days::rep) == sizeof(std::int64_t)) {
    // libstdc++: a local_days reaches past LocalTime.
    const local_days first = std::chrono::floor<days>(LocalTime::min());
    const local_days last = std::chrono::floor<days>(LocalTime::max());
    CHECK_FALSE(zone.first_instant(first));
    CHECK_FALSE(zone.first_instant(last));
    CHECK_FALSE(zone.first_instant(local_days::min()));
    CHECK_FALSE(zone.first_instant(local_days::max()));
    CHECK(zone.first_instant(first + days{1}).has_value());
    CHECK(zone.first_instant(last - days{1}).has_value());
  } else {
    CHECK(zone.first_instant(local_days::min()).has_value());
    CHECK(zone.first_instant(local_days::max()).has_value());
  }
}

TEST_CASE("conversions agree with a scan of every period",
          "[view][zone_offsets]") {
  // A fixed seed: a failure must reproduce.
  std::seed_seq seed{2024, 3, 10};
  std::mt19937_64 random{seed};
  std::uniform_int_distribution<int> quarter_offset{-26 * 4, 26 * 4};
  std::uniform_int_distribution<int> gap_minutes{1, 3 * 24 * 60};
  std::uniform_int_distribution<int> around_minutes{-3 * 24 * 60, 3 * 24 * 60};
  for (int round = 0; round < 200; ++round) {
    std::vector<Transition> transitions;
    core::Time at = utc(2024, 1, 2);
    for (int i = 0; i < 12; ++i) {
      at += std::chrono::minutes{gap_minutes(random)};
      transitions.push_back(
          change(at, std::chrono::minutes{15 * quarter_offset(random)},
                 i % 3 == 0 ? "X" : "Y"));
    }
    const ZoneOffsets zone =
        table(year_2024(), clock(0s, "X"), std::move(transitions));
    const auto periods = mov::test::view::scan_periods(zone);
    for (const Transition& t : zone.transitions()) {
      for (int i = 0; i < 8; ++i) {
        const LocalTime l =
            zone.local(t.at) + std::chrono::minutes{around_minutes(random)};
        CAPTURE(round, l.time_since_epoch().count());
        CHECK(mov::test::view::instants_violation(zone, periods, l)
                  .value_or(nothing_wrong) == nothing_wrong);
        const auto day = std::chrono::floor<std::chrono::days>(l);
        CHECK(zone.first_instant(day) ==
              mov::test::view::scan_first_instant(periods, day));
      }
    }
  }
}
