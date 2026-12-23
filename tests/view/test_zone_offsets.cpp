// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The zone table (docs/chart-design.md section 5.5): what make accepts,
// both directions of the conversion around every kind of transition, and
// the join of two tables.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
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
using mov::test::view::nothing_wrong;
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
using view::ZoneMergeError;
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

// chicago_2024 cut to the part of the year in [begin, end).
ZoneOffsets chicago_between(core::Time begin, core::Time end) {
  const ZoneOffsets whole = chicago_2024();
  std::vector<Transition> inside;
  for (const Transition& t : whole.transitions()) {
    if (begin < t.at and t.at < end) {
      inside.push_back(t);
    }
  }
  return table(range(begin, end), whole.clock_at(begin), std::move(inside));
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
          change(at, std::chrono::minutes{15 * quarter_offset(random)}, "X"));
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

TEST_CASE("tables of one zone over overlapping spans merge",
          "[view][zone_offsets]") {
  const ZoneOffsets whole = chicago_2024();
  const core::Time start = utc(2024, 1, 1);
  const core::Time end = utc(2025, 1, 1);
  const ZoneOffsets spring = chicago_between(start, utc(2024, 7, 1));
  const ZoneOffsets autumn = chicago_between(utc(2024, 6, 1), end);
  CHECK(spring.merge(autumn) == whole);
  CHECK(autumn.merge(spring) == whole);

  // One inside the other, and a table with itself.
  const ZoneOffsets june = chicago_between(utc(2024, 6, 1), utc(2024, 7, 1));
  CHECK(whole.merge(june) == whole);
  CHECK(june.merge(whole) == whole);
  CHECK(whole.merge(whole) == whole);

  // A transition exactly where one table ends belongs to the other.
  const core::Time change_at = utc(2024, 3, 10, 8);
  CHECK(chicago_between(start, change_at)
            .merge(chicago_between(utc(2024, 2, 1), end)) == whole);
  CHECK(chicago_between(start, change_at + one_ms)
            .merge(chicago_between(change_at, end)) == whole);
}

TEST_CASE("tables that share no instant do not merge", "[view][zone_offsets]") {
  const ZoneOffsets first = chicago_between(utc(2024, 1, 1), utc(2024, 2, 1));
  // Nothing says which transitions lie in the hole, and touching tables
  // give no evidence of being one zone.
  for (const core::Time begin : {utc(2024, 6, 1), utc(2024, 2, 1)}) {
    const ZoneOffsets later = chicago_between(begin, utc(2024, 7, 1));
    CHECK(first.merge(later) == std::unexpected{ZoneMergeError::disjoint});
    CHECK(later.merge(first) == std::unexpected{ZoneMergeError::disjoint});
  }
}

TEST_CASE("tables of different zones do not merge", "[view][zone_offsets]") {
  const ZoneOffsets chicago = chicago_2024();
  const auto conflict = std::unexpected{ZoneMergeError::conflict};
  // Another offset; the same offsets changing at another instant; the same
  // clocks under another name.
  CHECK(chicago.merge(santiago_2024()) == conflict);
  CHECK(chicago.merge(havana_2024()) == conflict);
  CHECK(chicago.merge(table(year_2024(), clock(-6h, "CST"), {})) == conflict);
  CHECK(chicago.merge(ZoneOffsets::utc()) == conflict);
  CHECK(table(year_2024(), clock(-6h, "CST"), {})
            .merge(table(year_2024(), clock(-6h, "MDT"), {})) == conflict);

  // Winter alone cannot tell Chicago from Regina, which has no daylight
  // saving; the header leaves that to the caller.
  const ZoneOffsets regina_winter =
      table(range(utc(2023, 12, 1), utc(2024, 2, 1)), clock(-6h, "CST"), {});
  const auto both = chicago.merge(regina_winter);
  REQUIRE(both.has_value());
  CHECK((both->covers() == range(utc(2023, 12, 1), utc(2025, 1, 1))));
}

TEST_CASE("a merge holds at most max_zone_transitions",
          "[view][zone_offsets]") {
  const core::Time start = utc(2024, 1, 1);
  constexpr int half = static_cast<int>(view::max_zone_transitions / 2) + 2;
  const auto seconds_from = [start](int s) {
    return start + std::chrono::seconds{s};
  };
  const auto alternating = [&](int first, int last) {
    std::vector<Transition> out;
    for (int s = first; s < last; ++s) {
      out.push_back(change(seconds_from(s), s % 2 == 0 ? 0h : 1h, "X"));
    }
    return out;
  };
  const ZoneOffsets early = table(range(start, seconds_from(half + 2)),
                                  clock(0s, "X"), alternating(1, half + 1));
  const ZoneOffsets late =
      table(range(seconds_from(half + 1), seconds_from((2 * half) + 1)),
            clock(half % 2 == 0 ? 0h : 1h, "X"), {});
  // `early` ends in the setting `late` starts with, so they agree.
  const ZoneOffsets busy =
      table(late.covers(), late.clock_at(late.covers().begin()),
            alternating(half + 2, (2 * half) + 1));
  CHECK(early.merge(late).has_value());
  CHECK(early.merge(busy) == std::unexpected{ZoneMergeError::too_many});
}
