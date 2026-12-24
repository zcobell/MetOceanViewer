// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The time axis' ticks (docs/chart-design.md section 5.5): the ladder of
// steps, the labels through every kind of transition, and the documented
// properties against a scan of the calendar.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/time_ticks.hpp"
#include "mov/view/zone_offsets.hpp"
#include "time_ticks_support.hpp"
#include "zone_tables.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;
using mov::test::view::answer_of;
using mov::test::view::clock;
using mov::test::view::nothing_wrong;
using mov::test::view::range;
using mov::test::view::table;
using mov::test::view::utc;
using view::ClockStep;
using view::DayStep;
using view::MonthStep;
using view::TimeAxisSpace;
using view::TimeStep;
using view::TimeTick;
using view::TimeTicks;
using view::ZoneOffsets;
using Labels = std::vector<std::string>;

// Labels of every kind as wide as each other.
TimeAxisSpace pixels(double extent, double spacing) {
  return {
      .extent_px = extent,
      .spacing = {.time_px = spacing, .day_px = spacing, .month_px = spacing}};
}

// Room for exactly `n` intervals: ticks at least 1/n of the window apart.
TimeAxisSpace room_for(int n) { return pixels(100.0 * n, 100.0); }

// Details' plot in the approved drawings, 441 px wide. The spacings are about
// those of "00:00", "Dec 22" and "Dec 2026" in its font, with a gap of 8.
constexpr view::TimeLabelSpacing plain_labels{
    .time_px = 41.0, .day_px = 46.0, .month_px = 64.0};
TimeAxisSpace panel(view::TimeLabelSpacing spacing = plain_labels) {
  return {.extent_px = 441.0, .spacing = spacing};
}

TimeTicks checked_ticks(core::TimeRange window, const TimeAxisSpace& space,
                        const ZoneOffsets& zone) {
  TimeTicks ticks = view::time_ticks(window, space, zone);
  CHECK(mov::test::view::ticks_violation(window, space, zone, answer_of(ticks))
            .value_or(nothing_wrong) == nothing_wrong);
  return ticks;
}

Labels labels_of(const TimeTicks& ticks, const ZoneOffsets& zone) {
  return core::to_vector(ticks.ticks() |
                         std::views::transform([&zone](const TimeTick& t) {
                           return mov::test::view::reference_label(t, zone);
                         }));
}

Labels labels(core::TimeRange window, int intervals, const ZoneOffsets& zone) {
  return labels_of(checked_ticks(window, room_for(intervals), zone), zone);
}

std::vector<core::Time> times_of(const TimeTicks& ticks) {
  return core::to_vector(ticks.ticks() | std::views::transform(&TimeTick::at));
}

// The step for ticks at least `gap` apart, over a window of 6 gaps: past
// 10,000-year steps, but inside the calendar.
std::optional<TimeStep> step_for(std::chrono::milliseconds gap) {
  const core::Time begin = utc(-20'000, 1, 1);
  return checked_ticks(range(begin, begin + (6 * gap)), room_for(6),
                       ZoneOffsets::utc())
      .step();
}

}  // namespace

TEST_CASE("an hourly axis names the hours and the days", "[view][time_ticks]") {
  const ZoneOffsets zone = ZoneOffsets::utc();
  // It starts and ends between two ticks.
  const auto window = range(utc(2024, 11, 3, 21, 30), utc(2024, 11, 4, 1, 30));
  const TimeTicks ticks = checked_ticks(window, room_for(4), zone);
  CHECK(ticks.step() == TimeStep{ClockStep{1h}});
  CHECK(labels_of(ticks, zone) == Labels{"22:00", "23:00", "Nov 4", "01:00"});
  const std::array expected{50.0, 150.0, 250.0, 350.0};
  CHECK(std::ranges::equal(ticks.ticks(), expected, {}, &TimeTick::x));
  CHECK(std::ranges::none_of(
      ticks.ticks(), [](const TimeTick& t) { return t.offset.has_value(); }));
  // The start is in the window and the end is not.
  CHECK(labels(range(utc(2024, 11, 3, 22), utc(2024, 11, 4, 2)), 4, zone) ==
        Labels{"22:00", "23:00", "Nov 4", "01:00"});
}

TEST_CASE("the step is the smallest that keeps the spacing",
          "[view][time_ticks]") {
  using Row = std::pair<std::chrono::milliseconds, TimeStep>;  // shortest
  const std::vector<Row> ladder{
      {1min, ClockStep{1min}},
      {5min, ClockStep{5min}},
      {15min, ClockStep{15min}},
      {30min, ClockStep{30min}},
      {1h, ClockStep{1h}},
      {3h, ClockStep{3h}},
      {6h, ClockStep{6h}},
      {12h, ClockStep{12h}},
      {24h, DayStep{1}},
      {48h, DayStep{2}},
      {7 * 24h, DayStep{7}},
      {14 * 24h, DayStep{14}},
      {28 * 24h, MonthStep{1}},
      {90 * 24h, MonthStep{3}},
      {181 * 24h, MonthStep{6}},
      {365 * 24h, MonthStep{12}},
      {2 * 365 * 24h, MonthStep{2 * 12}},
      {5 * 365 * 24h, MonthStep{5 * 12}},
      {10 * 365 * 24h, MonthStep{10 * 12}},
      {20 * 365 * 24h, MonthStep{20 * 12}},
      {50 * 365 * 24h, MonthStep{50 * 12}},
      {100 * 365 * 24h, MonthStep{100 * 12}},
      {200 * 365 * 24h, MonthStep{200 * 12}},
      {500 * 365 * 24h, MonthStep{500 * 12}},
      {1000 * 365 * 24h, MonthStep{1000 * 12}},
      {2000 * 365 * 24h, MonthStep{2000 * 12}},
      {5000 * 365 * 24h, MonthStep{5000 * 12}},
  };
  CHECK(step_for(1ms) == TimeStep{ClockStep{1min}});
  for (std::size_t i = 0; i < ladder.size(); ++i) {
    CAPTURE(i);
    CHECK(step_for(ladder[i].first) == ladder[i].second);
    if (i + 1 < ladder.size()) {
      CHECK(step_for(ladder[i].first + 1ms) == ladder[i + 1].second);
    }
  }
  CHECK(step_for(ladder.back().first + 1ms) ==
        TimeStep{MonthStep{10'000 * 12}});
}

TEST_CASE("the panel's time axis is as drawn", "[view][time_ticks]") {
  // Chicago in December: midnight is 06:00 UTC.
  const ZoneOffsets zone =
      table(range(utc(2024, 1, 1), utc(2029, 1, 1)), clock(-6h, "CST"), {});
  const auto axis = [&zone](core::Time begin, std::chrono::hours width) {
    const TimeTicks ticks =
        checked_ticks(range(begin, begin + width), panel(), zone);
    return std::pair{ticks.step(), labels_of(ticks, zone)};
  };
  SECTION("three days: every twelve hours") {
    const auto [step, seen] = axis(utc(2026, 12, 19, 15), 72h);
    CHECK(step == TimeStep{ClockStep{12h}});
    CHECK(seen ==
          Labels{"12:00", "Dec 20", "12:00", "Dec 21", "12:00", "Dec 22"});
  }
  SECTION("zoomed to twenty hours: every three") {
    const auto [step, seen] = axis(utc(2026, 12, 21, 12), 20h);
    CHECK(step == TimeStep{ClockStep{3h}});
    CHECK(seen == Labels{"06:00", "09:00", "12:00", "15:00", "18:00", "21:00",
                         "Dec 22"});
  }
  SECTION("seven days: every day") {
    const auto [step, seen] = axis(utc(2026, 12, 15, 15), 7 * 24h);
    CHECK(step == TimeStep{DayStep{1}});
    CHECK(seen == Labels{"Dec 16", "Dec 17", "Dec 18", "Dec 19", "Dec 20",
                         "Dec 21", "Dec 22"});
  }
  SECTION("thirty days: every week") {
    const auto [step, seen] = axis(utc(2026, 11, 22, 15), 30 * 24h);
    CHECK(step == TimeStep{DayStep{7}});
    CHECK(seen == Labels{"Nov 26", "Dec 3", "Dec 10", "Dec 17"});
  }
  SECTION("two years: every half year") {
    const auto [step, seen] = axis(utc(2024, 12, 22, 15), 730 * 24h);
    CHECK(step == TimeStep{MonthStep{6}});
    CHECK(seen == Labels{"Jan 2025", "Jul 2025", "Jan 2026", "Jul 2026"});
  }
}

TEST_CASE("a step needs room for its own labels alone", "[view][time_ticks]") {
  const auto step_in = [](std::chrono::hours width,
                          view::TimeLabelSpacing spacing) {
    const core::Time begin = utc(2026, 12, 19, 15);
    return checked_ticks(range(begin, begin + width), panel(spacing),
                         ZoneOffsets::utc())
        .step();
  };
  constexpr double wide = 113.0;
  // A repeated hour told by its name fits 12 h; by its offset it needs a day.
  CHECK(step_in(72h, {.time_px = 70.0, .day_px = 46.0, .month_px = 64.0}) ==
        TimeStep{ClockStep{12h}});
  CHECK(step_in(72h, {.time_px = wide, .day_px = 46.0, .month_px = 64.0}) ==
        TimeStep{DayStep{1}});
  // Midnight carries the day, so the clock's steps need its room too.
  CHECK(step_in(72h, {.time_px = 41.0, .day_px = wide, .month_px = 64.0}) ==
        TimeStep{DayStep{1}});
  // Days do not care for times and months, nor months for the others.
  CHECK(step_in(7 * 24h, {.time_px = wide, .day_px = 46.0, .month_px = wide}) ==
        TimeStep{DayStep{1}});
  CHECK(step_in(730 * 24h, {.time_px = wide, .day_px = wide, .month_px = 54}) ==
        TimeStep{MonthStep{3}});
}

TEST_CASE("a day's label wider than a month's step", "[view][time_ticks]") {
  // Thirty days with room for a day's label every 29.3: twice fourteen days is
  // too short, and three times longer than the month whose label fits.
  const auto ticks_from = [](core::Time begin) {
    return checked_ticks(
        range(begin, begin + (30 * 24h)),
        panel({.time_px = 41.0, .day_px = 430.0, .month_px = 64.0}),
        ZoneOffsets::utc());
  };
  const TimeTicks with_a_first = ticks_from(utc(2026, 11, 20));
  CHECK(with_a_first.step() == TimeStep{MonthStep{1}});
  CHECK(labels_of(with_a_first, ZoneOffsets::utc()) == Labels{"Dec 2026"});
  // No month starts here: the days are spaced for their own label.
  const TimeTicks without = ticks_from(utc(2026, 12, 1, 1));
  CHECK(without.step() == TimeStep{DayStep{14}});
  CHECK(without.ticks().size() == 1);
}

TEST_CASE("each step's labels name its unit", "[view][time_ticks]") {
  const ZoneOffsets zone = ZoneOffsets::utc();
  CHECK(labels(range(utc(2024, 12, 30), utc(2025, 1, 3)), 4, zone) ==
        Labels{"Dec 30", "Dec 31", "Jan 1", "Jan 2"});
  // Every second day, counted from 1970-01-01, not from the window.
  CHECK(labels(range(utc(2024, 1, 7), utc(2024, 1, 13)), 3, zone) ==
        Labels{"Jan 8", "Jan 10", "Jan 12"});
  CHECK(labels(range(utc(2024, 10, 15), utc(2025, 3, 2)), 5, zone) ==
        Labels{"Nov 2024", "Dec 2024", "Jan 2025", "Feb 2025", "Mar 2025"});
  CHECK(labels(range(utc(2023, 2, 1), utc(2025, 2, 1)), 9, zone) ==
        Labels{"Apr 2023", "Jul 2023", "Oct 2023", "Jan 2024", "Apr 2024",
               "Jul 2024", "Oct 2024", "Jan 2025"});
  CHECK(labels(range(utc(2019, 6, 1), utc(2023, 6, 1)), 5, zone) ==
        Labels{"2020", "2021", "2022", "2023"});
}

TEST_CASE("a daily record of 146 years is ticked by decades",
          "[view][time_ticks]") {
  const ZoneOffsets zone = ZoneOffsets::utc();
  const auto ticks = checked_ticks(range(utc(1880, 1, 1), utc(2026, 1, 1)),
                                   room_for(15), zone);
  CHECK(ticks.step() == TimeStep{MonthStep{120}});
  CHECK(labels_of(ticks, zone) ==
        Labels{"1880", "1890", "1900", "1910", "1920", "1930", "1940", "1950",
               "1960", "1970", "1980", "1990", "2000", "2010", "2020"});
}

TEST_CASE("a repeated hour is ticked twice, with its offsets",
          "[view][time_ticks]") {
  const ZoneOffsets zone = mov::test::view::chicago_2024();
  const core::Time midnight = utc(2024, 11, 3, 5);
  const auto hourly =
      checked_ticks(range(midnight, midnight + 7h), room_for(7), zone);
  CHECK(labels_of(hourly, zone) == Labels{"Nov 3", "01:00 CDT", "01:00 CST",
                                          "02:00", "03:00", "04:00", "05:00"});
  REQUIRE(hourly.ticks().size() == 7);
  CHECK(hourly.ticks()[1].offset == std::optional<std::chrono::seconds>{-5h});
  CHECK(hourly.ticks()[2].offset == std::optional<std::chrono::seconds>{-6h});
  CHECK(hourly.ticks()[2].at == utc(2024, 11, 3, 7));

  // The half hours go round once per offset, in the order of time.
  CHECK(labels(range(midnight, midnight + 4h), 8, zone) ==
        Labels{"Nov 3", "00:30", "01:00 CDT", "01:30 CDT", "01:00 CST",
               "01:30 CST", "02:00", "02:30"});

  // Only the second 01:00 in the window: it still says which one it is.
  CHECK(labels(range(utc(2024, 11, 3, 6, 30), utc(2024, 11, 3, 8, 30)), 2,
               zone) == Labels{"01:00 CST", "02:00"});
}

TEST_CASE("a skipped hour has no tick", "[view][time_ticks]") {
  const ZoneOffsets zone = mov::test::view::chicago_2024();
  const core::Time midnight = utc(2024, 3, 10, 6);
  CHECK(labels(range(midnight, midnight + 6h), 6, zone) ==
        Labels{"Mar 10", "01:00", "03:00", "04:00", "05:00", "06:00"});
}

TEST_CASE("a skipped hour does not change the step", "[view][time_ticks]") {
  const ZoneOffsets zone = mov::test::view::chicago_2024();
  const core::Time midnight = utc(2024, 3, 10, 6);
  const auto window = range(midnight, midnight + 24h);
  // Midnight to 03:00 lasts 2 h: with room for it 03:00 stays, else it goes,
  // and the rest of the axis keeps its 3 h.
  CHECK(labels(window, 12, zone) == Labels{"Mar 10", "03:00", "06:00", "09:00",
                                           "12:00", "15:00", "18:00", "21:00",
                                           "Mar 11"});
  CHECK(labels(window, 10, zone) == Labels{"Mar 10", "06:00", "09:00", "12:00",
                                           "15:00", "18:00", "21:00",
                                           "Mar 11"});
  for (int hours = -48; hours <= 48; ++hours) {
    CAPTURE(hours);
    const core::Time begin = midnight + std::chrono::hours{hours};
    CHECK(checked_ticks(range(begin, begin + 24h), room_for(10), zone).step() ==
          TimeStep{ClockStep{3h}});
  }
}

TEST_CASE("days are ticked at local midnight across transitions",
          "[view][time_ticks]") {
  const ZoneOffsets zone = mov::test::view::chicago_2024();
  const auto days = checked_ticks(
      range(utc(2024, 3, 8, 6), utc(2024, 3, 13, 5)), room_for(6), zone);
  CHECK(labels_of(days, zone) ==
        Labels{"Mar 8", "Mar 9", "Mar 10", "Mar 11", "Mar 12"});
  CHECK(times_of(days) == std::vector{utc(2024, 3, 8, 6), utc(2024, 3, 9, 6),
                                      utc(2024, 3, 10, 6), utc(2024, 3, 11, 5),
                                      utc(2024, 3, 12, 5)});

  const auto months =
      checked_ticks(mov::test::view::year_2024(), room_for(14), zone);
  CHECK(months.step() == TimeStep{MonthStep{1}});
  REQUIRE(months.ticks().size() == 12);
  CHECK(months.ticks()[0].at == utc(2024, 1, 1, 6));
  CHECK(months.ticks()[3].at == utc(2024, 4, 1, 5));
}

TEST_CASE("a day without a midnight is ticked at its first instant",
          "[view][time_ticks]") {
  const ZoneOffsets zone = mov::test::view::santiago_2024();
  const auto hours = checked_ticks(
      range(utc(2024, 9, 8, 2), utc(2024, 9, 8, 7)), room_for(5), zone);
  CHECK(labels_of(hours, zone) ==
        Labels{"22:00", "23:00", "Sep 8", "02:00", "03:00"});
  REQUIRE(hours.ticks().size() == 5);
  CHECK(hours.ticks()[2].at == utc(2024, 9, 8, 4));

  const auto days = checked_ticks(
      range(utc(2024, 9, 7, 4), utc(2024, 9, 10, 3)), room_for(4), zone);
  CHECK(times_of(days) == std::vector{utc(2024, 9, 7, 4), utc(2024, 9, 8, 4),
                                      utc(2024, 9, 9, 3)});
}

TEST_CASE("a transition around midnight keeps labels apart",
          "[view][time_ticks]") {
  // Santiago's 23:00 happens twice before one midnight.
  CHECK(labels(range(utc(2024, 4, 7, 1), utc(2024, 4, 7, 6)), 5,
               mov::test::view::santiago_2024()) ==
        Labels{"22:00", "23:00 -03", "23:00 -04", "Apr 7", "01:00"});
  // Havana's midnight happens twice: the first starts the day.
  const ZoneOffsets havana = mov::test::view::havana_2024();
  const core::Time evening = utc(2024, 11, 3, 3);
  CHECK(labels(range(evening, evening + 5h), 5, havana) ==
        Labels{"23:00", "Nov 3", "00:00 CST", "01:00", "02:00"});
  // St. John's went back a minute after midnight: the 29th starts, the 28th
  // is back for an hour, and the second midnight says which it is.
  CHECK(labels(range(utc(2006, 10, 29, 1, 30), utc(2006, 10, 29, 4, 30)), 6,
               mov::test::view::st_johns_2006()) ==
        Labels{"23:00", "23:30 NDT", "Oct 29", "23:30 NST", "00:00 NST",
               "00:30"});
  // Toronto's March 31 started at 00:30, half an hour after 23:00 and half
  // an hour before 01:00: the day's label stays and those two go.
  const core::Time change = utc(1919, 3, 31, 4, 30);
  CHECK(labels(range(change - 3h, change + 3h), 6,
               mov::test::view::toronto_1919()) ==
        Labels{"21:00", "22:00", "Mar 31", "02:00", "03:00"});
  // With room for one tick in 2 h, the second goes.
  CHECK(labels(range(evening, evening + 24h), 12, havana) ==
        Labels{"Nov 3", "03:00", "06:00", "09:00", "12:00", "15:00", "18:00",
               "21:00"});
}

TEST_CASE("a repeated time under one abbreviation is told by its offset",
          "[view][time_ticks]") {
  CHECK(labels(range(utc(2014, 10, 25, 19), utc(2014, 10, 26, 2)), 7,
               mov::test::view::moscow_2014()) ==
        Labels{"23:00", "Oct 26", "01:00 UTC+04:00", "01:00 UTC+03:00", "02:00",
               "03:00", "04:00"});
  CHECK(
      labels(range(utc(2015, 8, 14, 14), utc(2015, 8, 14, 16, 30)), 5,
             mov::test::view::pyongyang_2015()) ==
      Labels{"23:00", "23:30 UTC+09:00", "23:30 UTC+08:30", "Aug 15", "00:30"});
}

TEST_CASE("half an hour of daylight saving", "[view][time_ticks]") {
  const ZoneOffsets zone = mov::test::view::lord_howe_2024();
  CHECK(labels(range(utc(2024, 4, 6, 13), utc(2024, 4, 6, 17)), 8, zone) ==
        Labels{"Apr 7", "00:30", "01:00", "01:30 +11", "01:30 +1030", "02:00",
               "02:30", "03:00"});
  CHECK(labels(range(utc(2024, 10, 5, 13, 30), utc(2024, 10, 5, 17, 30)), 8,
               zone) == Labels{"Oct 6", "00:30", "01:00", "01:30", "02:30",
                               "03:00", "03:30", "04:00"});
}

TEST_CASE("offsets of odd minutes and seconds", "[view][time_ticks]") {
  const auto kathmandu =
      checked_ticks(range(utc(2023, 12, 31, 18), utc(2023, 12, 31, 22)),
                    room_for(4), mov::test::view::kathmandu());
  CHECK(labels_of(kathmandu, mov::test::view::kathmandu()) ==
        Labels{"Jan 1", "01:00", "02:00", "03:00"});
  CHECK(times_of(kathmandu).front() == utc(2023, 12, 31, 18, 15));

  // Monrovia: the round half hours move from :14:30 and :44:30 UTC to :00
  // and :30, and midnight of the 7th never happened. 01:00 comes 15 minutes
  // and 30 seconds after the 7th starts, too close for its label.
  const auto monrovia =
      checked_ticks(range(utc(1972, 1, 6, 23), utc(1972, 1, 7, 2, 30)),
                    room_for(7), mov::test::view::monrovia());
  CHECK(labels_of(monrovia, mov::test::view::monrovia()) ==
        Labels{"22:30", "23:00", "23:30", "Jan 7", "01:30", "02:00"});
  CHECK(times_of(monrovia) ==
        std::vector{utc(1972, 1, 6, 23, 14, 30), utc(1972, 1, 6, 23, 44, 30),
                    utc(1972, 1, 7, 0, 14, 30), utc(1972, 1, 7, 0, 44, 30),
                    utc(1972, 1, 7, 1, 30), utc(1972, 1, 7, 2)});
}

TEST_CASE("a skipped day has no tick and a repeated one has two",
          "[view][time_ticks]") {
  const ZoneOffsets apia = mov::test::view::apia_2011();
  const auto window = range(utc(2011, 12, 29, 10), utc(2012, 1, 1, 10));
  const auto days = checked_ticks(window, room_for(3), apia);
  CHECK(labels_of(days, apia) == Labels{"Dec 29", "Dec 31", "Jan 1"});
  CHECK(days.ticks()[1].at == utc(2011, 12, 30, 10));
  CHECK(labels(window, 6, apia) ==
        Labels{"Dec 29", "12:00", "Dec 31", "12:00", "Jan 1", "12:00"});

  CHECK(labels(range(utc(1969, 9, 29, 13), utc(1969, 10, 1, 13)), 8,
               mov::test::view::kwajalein_1969()) ==
        Labels{"Sep 30", "06:00 +11", "12:00 +11", "18:00 +11", "06:00 -12",
               "12:00 -12", "18:00 -12", "Oct 1"});
}

TEST_CASE("a step that could miss the window is not taken",
          "[view][time_ticks]") {
  // 7 days fit twice in the room for 2 labels only on paper: 5.9 days may
  // hold no seventh day. Every fourth day is always there.
  const auto width = std::chrono::minutes{8496};
  const core::Time begin = utc(2024, 5, 2, 1);
  const auto labels_at = [&](std::chrono::days pan) {
    const auto ticks = checked_ticks(range(begin + pan, begin + pan + width),
                                     room_for(2), ZoneOffsets::utc());
    CHECK(ticks.step() == TimeStep{DayStep{4}});
    return labels_of(ticks, ZoneOffsets::utc());
  };
  using std::chrono::days;
  CHECK(labels_at(days{0}) == Labels{"May 5"});
  CHECK(labels_at(days{1}) == Labels{"May 5"});
  CHECK(labels_at(days{2}) == Labels{"May 5", "May 9"});
  CHECK(labels_at(days{3}) == Labels{"May 9"});
}

TEST_CASE("an axis with room for one label has one", "[view][time_ticks]") {
  // January 11 to 13 holds no fourth day since 1970, so the 2-day step's
  // tick is labelled.
  const auto ticks = checked_ticks(range(utc(2024, 1, 11), utc(2024, 1, 14)),
                                   room_for(1), ZoneOffsets::utc());
  CHECK(labels_of(ticks, ZoneOffsets::utc()) == Labels{"Jan 12"});
  CHECK(ticks.step() == TimeStep{DayStep{2}});
}

TEST_CASE("an axis with no room has no ticks and no step",
          "[view][time_ticks]") {
  constexpr double infinity = std::numeric_limits<double>::infinity();
  constexpr double nan = std::numeric_limits<double>::quiet_NaN();
  const auto window = range(utc(2024, 1, 1), utc(2024, 1, 2));
  const auto ticks_in = [&window](const TimeAxisSpace& space) {
    return checked_ticks(window, space, ZoneOffsets::utc());
  };
  CHECK_FALSE(ticks_in(pixels(1200.0, 50.0)).ticks().empty());
  CHECK_FALSE(ticks_in(pixels(50.0, 50.0)).ticks().empty());
  for (const TimeAxisSpace& space :
       {pixels(0.0, 50.0), pixels(1200.0, 0.0), pixels(-5.0, 50.0),
        pixels(40.0, 50.0), pixels(nan, 50.0), pixels(1200.0, nan),
        pixels(infinity, 50.0), pixels(1200.0, infinity)}) {
    CHECK(ticks_in(space).ticks().empty());
    CHECK_FALSE(ticks_in(space).step());
  }
  // One kind that is not measured, or too wide, is enough.
  for (const double px : {0.0, nan, 442.0}) {
    CHECK_FALSE(
        ticks_in(panel({.time_px = px, .day_px = 46, .month_px = 64})).step());
    CHECK_FALSE(
        ticks_in(panel({.time_px = 41, .day_px = px, .month_px = 64})).step());
    CHECK_FALSE(
        ticks_in(panel({.time_px = 41, .day_px = 46, .month_px = px})).step());
  }
}

TEST_CASE("the tick checks refuse wrong answers", "[view][time_ticks]") {
  const auto window = range(utc(2024, 1, 1), utc(2024, 1, 2));
  const auto decades = range(utc(-20'000, 1, 1), utc(20'000, 1, 1));
  const ZoneOffsets zone = ZoneOffsets::utc();
  const auto refused = [&zone](core::TimeRange w,
                               const mov::test::view::Answer& a) {
    return mov::test::view::ticks_violation(w, room_for(10), zone, a)
        .has_value();
  };
  const auto right = answer_of(view::time_ticks(window, room_for(10), zone));
  CHECK_FALSE(refused(window, right));

  // No ticks, a step without any, and one that is not the smallest.
  CHECK(refused(window, {.step = std::nullopt, .ticks = {}}));
  CHECK(refused(window, {.step = right.step, .ticks = {}}));
  CHECK(refused(window, {.step = MonthStep{120'000}, .ticks = right.ticks}));
  CHECK(refused(window, {.step = ClockStep{0min}, .ticks = right.ticks}));
  CHECK(refused(window, {.step = ClockStep{-1h}, .ticks = right.ticks}));
  // Refused before a scan of 40,000 years by the minute.
  CHECK(refused(decades, {.step = std::nullopt, .ticks = {}}));
  CHECK(refused(decades, {.step = ClockStep{1min},
                          .ticks = {{.at = decades.begin(),
                                     .x = 0.0,
                                     .label = view::TickLabel::day,
                                     .offset = std::nullopt}}}));
  // A tick beside its place, and one left out.
  auto shifted = right;
  shifted.ticks.back().x += 0.5;
  CHECK(refused(window, shifted));
  auto short_of_one = right;
  short_of_one.ticks.pop_back();
  CHECK(refused(window, short_of_one));
}

TEST_CASE("a window of an instant has the tick on it or none",
          "[view][time_ticks]") {
  const auto instant = [](core::Time t) {
    return labels(range(t, t + 1ms), 20, ZoneOffsets::utc());
  };
  CHECK(instant(utc(2024, 1, 2, 14, 37)) == Labels{"14:37"});
  CHECK(instant(utc(2024, 1, 2, 14, 37, 12)).empty());
  CHECK(instant(utc(2024, 1, 2, 14, 37) + 1ms).empty());
  CHECK(instant(utc(2000, 1, 1)) == Labels{"Jan 1"});

  // Seconds: a label is a minute, so a tick is too.
  CHECK(labels(range(utc(2024, 1, 2, 14, 37, 50), utc(2024, 1, 2, 14, 38, 20)),
               20, ZoneOffsets::utc()) == Labels{"14:38"});
}

TEST_CASE("ticks are total at Time's limits", "[view][time_ticks]") {
  const core::Time least = core::Time::min();
  const core::Time most = core::Time::max();
  const core::Time exact{std::chrono::milliseconds{core::max_abs_time_ms}};
  const core::Time epoch{};
  const std::array windows{
      range(least, most),       range(least, least + 1ms),
      range(most - 1ms, most),  range(epoch, most),
      range(least, epoch),      range(epoch - exact.time_since_epoch(), exact),
      range(exact - 24h, exact)};
  const auto in_calendar = [](const core::TimeRange& window) {
    return window.begin() < utc(20'000, 1, 1) and
           utc(-20'000, 1, 1) < window.end();
  };
  for (const ZoneOffsets& zone :
       {ZoneOffsets::utc(),
        table(range(least, most), clock(26h, "E"),
              {{.at = least + 1ms, .clock = clock(-26h, "W")},
               {.at = most - 1ms, .clock = clock(26h, "E")}})}) {
    for (const core::TimeRange& window : windows) {
      for (const int intervals : {1, 7, 1000}) {
        const TimeTicks ticks =
            view::time_ticks(window, room_for(intervals), zone);
        CHECK(mov::test::view::shape_violation(window, room_for(intervals),
                                               zone, answer_of(ticks))
                  .value_or(nothing_wrong) == nothing_wrong);
        CHECK(ticks.ticks().empty() != in_calendar(window));
      }
    }
  }
  // The calendar's last days (its last two are margin for the offsets), and
  // the time past them.
  const core::Time near_end = utc(32767, 12, 27);
  CHECK(labels_of(view::time_ticks(range(near_end, near_end + 96h), room_for(4),
                                   ZoneOffsets::utc()),
                  ZoneOffsets::utc()) == Labels{"Dec 27", "Dec 28"});
  CHECK(view::time_ticks(range(exact - 24h, exact), room_for(8),
                         ZoneOffsets::utc())
            .ticks()
            .empty());
}

TEST_CASE("ticks keep their places under a pan", "[view][time_ticks]") {
  // Chicago in summer: no transition enters the window.
  const ZoneOffsets zone = mov::test::view::chicago_2024();
  for (const int intervals : {2, 3, 4, 9}) {
    for (const int minutes :
         {9, 100, 160, 26 * 60, 8496, 9 * 24 * 60, 75 * 24 * 60}) {
      const std::chrono::minutes width{minutes};
      const core::Time begin = utc(2024, 4, 2, 3, 17);
      const TimeTicks before =
          checked_ticks(range(begin, begin + width), room_for(intervals), zone);
      REQUIRE(not before.ticks().empty());
      for (int i = 1; i <= 50; ++i) {
        const core::Time moved = begin + (i * width / 50);
        const TimeTicks after = checked_ticks(range(moved, moved + width),
                                              room_for(intervals), zone);
        CAPTURE(intervals, minutes, i);
        CHECK(after.step() == before.step());
        CHECK(core::to_vector(
                  times_of(before) | std::views::filter([&](core::Time t) {
                    return t >= moved;
                  })) == core::to_vector(times_of(after) |
                                         std::views::filter([&](core::Time t) {
                                           return t < begin + width;
                                         })));
      }
    }
  }
}

TEST_CASE("ticks near the calendar's last year", "[view][time_ticks]") {
  // The next grid date after the last tick is past year 32767.
  CHECK(labels(range(utc(29'500, 1, 1), utc(32'600, 1, 1)), 4,
               ZoneOffsets::utc()) == Labels{"30000", "31000", "32000"});
}

TEST_CASE("ticks agree with a scan of the calendar", "[view][time_ticks]") {
  // A fixed seed: a failure must reproduce.
  std::seed_seq seed{1970, 1, 1};
  std::mt19937_64 random{seed};
  std::uniform_int_distribution<int> offset_quarters{-14 * 4, 14 * 4};
  std::uniform_int_distribution<int> gap_hours{1, 40 * 24};
  std::uniform_int_distribution<int> intervals{1, 40};
  std::uniform_int_distribution<std::size_t> name{0, 2};
  std::uniform_int_distribution<int> start_minutes{0, 200 * 24 * 60};
  std::uniform_real_distribution<double> log_minutes{0.0, 6.0};
  std::uniform_real_distribution<double> label_px{20.0, 400.0};
  // Shared by several settings, and empty.
  constexpr std::array names{"", "X", "Y"};
  for (int round = 0; round < 400; ++round) {
    std::vector<view::Transition> transitions;
    core::Time at = utc(2024, 1, 1);
    for (int i = 0; i < 10; ++i) {
      at += std::chrono::hours{gap_hours(random)};
      transitions.push_back(
          {.at = at,
           .clock = clock(std::chrono::minutes{15 * offset_quarters(random)},
                          names.at(name(random)))});
    }
    const ZoneOffsets zone = table(range(utc(2023, 1, 1), utc(2027, 1, 1)),
                                   clock(0s, "X"), std::move(transitions));
    const core::Time begin =
        utc(2023, 12, 1) + std::chrono::minutes{start_minutes(random)};
    const auto width = std::chrono::minutes{
        static_cast<int>(std::pow(10.0, log_minutes(random)))};
    CAPTURE(round, begin.time_since_epoch().count(), width.count());
    const auto window = range(begin, begin + width);
    const double extent = 100.0 * intervals(random);
    static_cast<void>(checked_ticks(window, pixels(extent, 100.0), zone));
    static_cast<void>(checked_ticks(window,
                                    {.extent_px = extent,
                                     .spacing = {.time_px = label_px(random),
                                                 .day_px = label_px(random),
                                                 .month_px = label_px(random)}},
                                    zone));
  }
}
