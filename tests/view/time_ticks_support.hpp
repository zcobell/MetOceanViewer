// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The documented properties of ZoneOffsets and time_ticks, checked against
// scans over every period of a table: shared by the unit tests and
// fuzz_time_ticks, so it uses no Catch2. The scans are written from the
// headers' contracts and share no code with src.

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <functional>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/core/time.hpp"
#include "mov/core/windows.hpp"
#include "mov/view/tick_space.hpp"
#include "mov/view/time_ticks.hpp"
#include "mov/view/zone_offsets.hpp"

namespace mov::test::view {

using mov::view::LocalTime;
using mov::view::TickLabel;
using mov::view::TimeStep;
using mov::view::TimeTick;
using mov::view::ZoneOffsets;

/// What a test shows for a check that found nothing wrong.
inline constexpr std::string_view nothing_wrong{"nothing wrong"};

/// The scans add offsets to times without saturating: they take times
/// within this many milliseconds of the epoch.
inline constexpr std::int64_t scan_limit_ms = std::int64_t{1} << 60;

/// One stretch of constant offset, [from, until).
struct ScanPeriod {
  core::Time from;
  core::Time until;
  std::chrono::seconds offset;
};

[[nodiscard]] inline std::vector<ScanPeriod> scan_periods(
    const ZoneOffsets& zone) {
  std::vector<ScanPeriod> out{
      {.from = core::Time::min(),
       .until = core::Time::max(),
       .offset = zone.clock_at(core::Time::min()).offset}};
  for (const auto& t : zone.transitions()) {
    out.back().until = t.at;
    out.push_back(
        {.from = t.at, .until = core::Time::max(), .offset = t.clock.offset});
  }
  return out;
}

[[nodiscard]] inline core::Time as_instant(LocalTime l,
                                           std::chrono::seconds offset) {
  return core::Time{l.time_since_epoch() - offset};
}

/// Every instant at which clocks read `l`, in order.
[[nodiscard]] inline std::vector<core::Time> scan_readings(
    std::span<const ScanPeriod> periods, LocalTime l) {
  std::vector<core::Time> out;
  for (const auto& p : periods) {
    const core::Time t = as_instant(l, p.offset);
    if (p.from <= t and t < p.until) {
      out.push_back(t);
    }
  }
  return out;
}

/// The first instant whose local time is in [from, to).
[[nodiscard]] inline std::optional<core::Time> scan_first_in(
    std::span<const ScanPeriod> periods, LocalTime from, LocalTime to) {
  for (const auto& p : periods) {
    const core::Time t = std::max(p.from, as_instant(from, p.offset));
    if (t < std::min(p.until, as_instant(to, p.offset))) {
      return t;
    }
  }
  return std::nullopt;
}

[[nodiscard]] inline std::optional<core::Time> scan_first_instant(
    std::span<const ScanPeriod> periods, std::chrono::local_days day) {
  return scan_first_in(periods, day, day + std::chrono::days{1});
}

/// What is wrong with zone.instants(l); nullopt when nothing is.
[[nodiscard]] inline std::optional<std::string_view> instants_violation(
    const ZoneOffsets& zone, std::span<const ScanPeriod> periods, LocalTime l) {
  const std::vector<core::Time> readings = scan_readings(periods, l);
  const mov::view::LocalInstants got = zone.instants(l);
  if (readings.empty()) {
    const auto later = scan_first_in(
        periods, l, LocalTime{std::chrono::milliseconds{2 * scan_limit_ms}});
    const auto* skipped = std::get_if<mov::view::Nonexistent>(&got);
    if (skipped == nullptr or later != skipped->next_valid) {
      return "a skipped local time";
    }
    return std::nullopt;
  }
  if (readings.size() == 1) {
    if (got !=
        mov::view::LocalInstants{mov::view::Unique{.at = readings.front()}}) {
      return "a local time read once";
    }
    return std::nullopt;
  }
  if (got != mov::view::LocalInstants{mov::view::Ambiguous{
                 .earlier = readings.front(), .later = readings.back()}}) {
    return "a local time read twice";
  }
  return std::nullopt;
}

/// The reference wording of a tick, in English: "14:00", "01:00 CDT" (with
/// the abbreviation where the time occurs twice), "Nov 3", "Nov 2024",
/// "2024".
[[nodiscard]] inline std::string reference_label(const TimeTick& tick,
                                                 const ZoneOffsets& zone) {
  using namespace std::chrono;
  constexpr std::array<std::string_view, 12> names{"Jan", "Feb", "Mar", "Apr",
                                                   "May", "Jun", "Jul", "Aug",
                                                   "Sep", "Oct", "Nov", "Dec"};
  const LocalTime l = zone.local(tick.at);
  const local_days date = floor<days>(l);
  const year_month_day ymd{date};
  const std::string_view name = names.at(unsigned{ymd.month()} - 1U);
  switch (tick.label) {
    case TickLabel::time: {
      const auto minute = floor<minutes>(l - date).count();
      const std::string clock =
          std::format("{:02}:{:02}", minute / 60, minute % 60);
      return tick.offset ? std::format("{} {}", clock,
                                       zone.clock_at(tick.at).abbreviation)
                         : clock;
    }
    case TickLabel::day:
      return std::format("{} {}", name, unsigned{ymd.day()});
    case TickLabel::month:
      return std::format("{} {}", name, int{ymd.year()});
    case TickLabel::year:
      return std::format("{}", int{ymd.year()});
  }
  return {};
}

/// Whether the step can be walked: positive, and a clock step divides a day.
/// Checked before every scan, so that a wrong step fails a test and cannot
/// stall it.
[[nodiscard]] inline bool is_walkable(const TimeStep& step) {
  if (const auto* c = std::get_if<mov::view::ClockStep>(&step)) {
    return c->length > std::chrono::minutes{0} and
           std::chrono::hours{24} % c->length == std::chrono::minutes{0};
  }
  if (const auto* d = std::get_if<mov::view::DayStep>(&step)) {
    return d->count > 0;
  }
  return std::get<mov::view::MonthStep>(step).count > 0;
}

/// Whether a day starts a tick of a day or month step.
[[nodiscard]] inline bool on_calendar_grid(const TimeStep& step,
                                           std::chrono::local_days day) {
  using namespace std::chrono;
  if (const auto* d = std::get_if<mov::view::DayStep>(&step)) {
    return day.time_since_epoch().count() % d->count == 0;
  }
  if (const auto* m = std::get_if<mov::view::MonthStep>(&step)) {
    const year_month_day ymd{day};
    const int month =
        (int{ymd.year()} * 12) + static_cast<int>(unsigned{ymd.month()}) - 1;
    return ymd.day() == std::chrono::day{1} and month % m->count == 0;
  }
  return false;
}

/// The label a calendar tick of `step` carries.
[[nodiscard]] inline TickLabel calendar_label(const TimeStep& step) {
  const auto* m = std::get_if<mov::view::MonthStep>(&step);
  if (m == nullptr) {
    return TickLabel::day;
  }
  return m->count % 12 == 0 ? TickLabel::year : TickLabel::month;
}

/// A tick the step puts in the window, before the spacing rule.
struct Candidate {
  core::Time at;
  TickLabel label;
  bool repeated;  ///< a `time` whose local time occurs more than once
};

/// Every such tick of a walkable step, by scanning the local days the window
/// can touch and,
/// for a clock step, their local times. For windows inside the calendar.
[[nodiscard]] inline std::vector<Candidate> scan_candidates(
    core::TimeRange window, const TimeStep& step,
    std::span<const ScanPeriod> periods) {
  using namespace std::chrono;
  constexpr days margin{2};  // more than max_zone_offset
  const local_days first_day =
      floor<days>(LocalTime{window.begin().time_since_epoch()}) - margin;
  const local_days last_day =
      floor<days>(LocalTime{window.end().time_since_epoch()}) + margin;
  const auto* clock = std::get_if<mov::view::ClockStep>(&step);
  std::vector<Candidate> out;
  for (local_days day = first_day; day <= last_day; day += days{1}) {
    if (clock == nullptr and not on_calendar_grid(step, day)) {
      continue;
    }
    const std::optional<core::Time> start = scan_first_instant(periods, day);
    if (start and window.contains(*start)) {
      out.push_back(
          {.at = *start, .label = calendar_label(step), .repeated = false});
    }
    if (clock == nullptr) {
      continue;
    }
    const auto times_a_day = days{1} / clock->length;
    for (const auto i :
         std::views::iota(decltype(times_a_day){0}, times_a_day)) {
      const LocalTime l = LocalTime{day} + (i * clock->length);
      const std::vector<core::Time> readings = scan_readings(periods, l);
      for (const core::Time t : readings) {
        if (window.contains(t) and t != start) {
          out.push_back({.at = t,
                         .label = TickLabel::time,
                         .repeated = readings.size() > 1});
        }
      }
    }
  }
  return out;
}

/// Whether a transition up to `t` set clocks back to an earlier date. After
/// one, a later transition can skip into a day that has had its tick.
[[nodiscard]] inline bool date_went_back(const ZoneOffsets& zone,
                                         core::Time t) {
  const auto date = [&zone](core::Time at) {
    return std::chrono::floor<std::chrono::days>(zone.local(at));
  };
  return std::ranges::any_of(
      zone.transitions(), [&](const mov::view::Transition& change) {
        return change.at <= t and
               date(change.at) < date(change.at - core::Time::duration{1});
      });
}

/// The room two ticks keep, less the rounding of their x.
[[nodiscard]] inline double least_gap_px(mov::view::TickSpace space) {
  return space.min_spacing_px -
         (16.0 * std::numeric_limits<double>::epsilon() * space.extent_px);
}

/// The properties that hold for every window, space and table.
[[nodiscard]] inline std::optional<std::string_view> shape_violation(
    core::TimeRange window, mov::view::TickSpace space, const ZoneOffsets& zone,
    const mov::view::TimeTicks& got) {
  const std::span<const TimeTick> ticks = got.ticks();
  const std::size_t intervals = mov::view::tick_intervals(space);
  if (ticks.size() > (intervals == 0 ? 0 : intervals + 1)) {
    return "too many ticks";
  }
  if (std::ranges::adjacent_find(ticks, std::ranges::greater_equal{},
                                 &TimeTick::at) != ticks.end()) {
    return "ticks out of order";
  }
  for (const TimeTick& t : ticks) {
    if (not window.contains(t.at)) {
      return "a tick outside the window";
    }
    if (not(t.x >= 0.0 and t.x <= space.extent_px)) {
      return "x outside the axis";
    }
    if (t.offset and (t.label != TickLabel::time or
                      *t.offset != zone.clock_at(t.at).offset)) {
      return "a wrong offset";
    }
  }
  const double room = least_gap_px(space);
  if (std::ranges::adjacent_find(ticks,
                                 [room](const TimeTick& a, const TimeTick& b) {
                                   return b.x - a.x < room;
                                 }) != ticks.end()) {
    return "ticks closer than min_spacing_px";
  }
  if (std::ranges::adjacent_find(
          ticks, [&zone](const TimeTick& a, const TimeTick& b) {
            // With the offset in seconds, as two offsets may share an
            // abbreviation.
            return a.label == b.label and a.offset == b.offset and
                   reference_label(a, zone) == reference_label(b, zone) and
                   not date_went_back(zone, b.at);
          }) != ticks.end()) {
    return "adjacent labels read the same";
  }
  return std::nullopt;
}

/// The ticks are the scan's candidates, all of them except those closer
/// than min_spacing_px to a tick of at least their rank. For windows inside
/// the calendar.
[[nodiscard]] inline std::optional<std::string_view> ticks_violation(
    core::TimeRange window, mov::view::TickSpace space, const ZoneOffsets& zone,
    const mov::view::TimeTicks& got) {
  if (const auto shape = shape_violation(window, space, zone, got)) {
    return shape;
  }
  if (mov::view::tick_intervals(space) == 0) {
    return std::nullopt;
  }
  if (not is_walkable(got.step())) {
    return "a step that is no step";
  }
  const std::vector<ScanPeriod> periods = scan_periods(zone);
  const std::vector<Candidate> candidates =
      scan_candidates(window, got.step(), periods);
  const std::span<const TimeTick> ticks = got.ticks();
  for (const TimeTick& t : ticks) {
    const bool wanted =
        std::ranges::any_of(candidates, [&](const Candidate& c) {
          return c.at == t.at and c.label == t.label and
                 c.repeated == t.offset.has_value();
        });
    if (not wanted) {
      return "a tick the step does not have";
    }
  }
  const double width =
      static_cast<double>((window.end() - window.begin()).count());
  // Past max_tick_intervals the ticks share the axis among intervals + 1;
  // and the rule rounds up to a whole millisecond.
  const auto parts = static_cast<double>(mov::view::tick_intervals(space) + 1);
  const double reach = std::max(space.min_spacing_px, space.extent_px / parts) +
                       (space.min_spacing_px - least_gap_px(space)) +
                       (2.0 * space.extent_px / width);
  for (const Candidate& c : candidates) {
    const double x = static_cast<double>((c.at - window.begin()).count()) /
                     width * space.extent_px;
    const bool accounted = std::ranges::any_of(ticks, [&](const TimeTick& t) {
      return t.at == c.at or (t.label >= c.label and std::abs(t.x - x) < reach);
    });
    if (not accounted) {
      return "a tick is missing";
    }
  }
  return std::nullopt;
}

}  // namespace mov::test::view
