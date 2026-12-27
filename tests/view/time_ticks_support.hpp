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
  mov::view::ClockSetting clock;
};

[[nodiscard]] inline std::vector<ScanPeriod> scan_periods(
    const ZoneOffsets& zone) {
  std::vector<ScanPeriod> out{{.from = core::Time::min(),
                               .until = core::Time::max(),
                               .clock = zone.clock_at(core::Time::min())}};
  for (const auto& t : zone.transitions()) {
    out.back().until = t.at;
    out.push_back({.from = t.at, .until = core::Time::max(), .clock = t.clock});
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
    const core::Time t = as_instant(l, p.clock.offset);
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
    const core::Time t = std::max(p.from, as_instant(from, p.clock.offset));
    if (t < std::min(p.until, as_instant(to, p.clock.offset))) {
      return t;
    }
  }
  return std::nullopt;
}

[[nodiscard]] inline std::optional<core::Time> scan_first_instant(
    std::span<const ScanPeriod> periods, std::chrono::local_days day) {
  return scan_first_in(periods, day, day + std::chrono::days{1});
}

/// Whether the instants that read `l` each have an abbreviation of their own.
[[nodiscard]] inline bool scan_names_tell_apart(
    std::span<const ScanPeriod> periods, LocalTime l) {
  std::vector<std::string> names;
  for (const auto& p : periods) {
    const core::Time t = as_instant(l, p.clock.offset);
    if (p.from <= t and t < p.until) {
      if (p.clock.abbreviation.empty() or
          std::ranges::find(names, p.clock.abbreviation) != names.end()) {
        return false;
      }
      names.push_back(p.clock.abbreviation);
    }
  }
  return true;
}

/// What is wrong with zone.instants(l); nullopt when nothing is.
[[nodiscard]] inline std::optional<std::string_view> instants_violation(
    const ZoneOffsets& zone, std::span<const ScanPeriod> periods, LocalTime l) {
  const std::vector<core::Time> readings = scan_readings(periods, l);
  const mov::view::LocalInstants got = zone.instants(l);
  if (zone.names_tell_apart(l) != scan_names_tell_apart(periods, l)) {
    return "whether the abbreviations tell a local time apart";
  }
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

/// "UTC+04:00", with the seconds when there are any.
[[nodiscard]] inline std::string offset_text(std::chrono::seconds offset) {
  const auto s = std::abs(offset.count());
  const std::string text =
      std::format("UTC{}{:02}:{:02}", offset.count() < 0 ? '-' : '+', s / 3600,
                  s / 60 % 60);
  return s % 60 == 0 ? text : std::format("{}:{:02}", text, s % 60);
}

/// The reference wording of a tick, in English: "14:00", "Nov 3",
/// "Nov 2024", "2024"; a time that occurs twice as names_tell_apart says,
/// "01:00 CDT" or "01:00 UTC+04:00".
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
      return tick.offset
                 ? std::format("{} {}", clock,
                               scan_names_tell_apart(scan_periods(zone), l)
                                   ? zone.clock_at(tick.at).abbreviation
                                   : offset_text(*tick.offset))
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

/// A step of time_ticks' list and the lengths its instances lie between.
struct ScanStep {
  TimeStep step;
  std::chrono::milliseconds shortest;
  std::chrono::milliseconds longest;
};

/// The header's list, typed here again.
[[nodiscard]] inline std::vector<ScanStep> scan_steps() {
  using namespace std::chrono;
  std::vector<ScanStep> out;
  for (const int m : {1, 5, 15, 30, 60, 180, 360, 720}) {
    out.push_back({.step = mov::view::ClockStep{minutes{m}},
                   .shortest = minutes{m},
                   .longest = minutes{m}});
  }
  for (const int d : {1, 2, 7, 14}) {
    out.push_back({.step = mov::view::DayStep{d},
                   .shortest = days{d},
                   .longest = days{d}});
  }
  out.push_back({.step = mov::view::MonthStep{1},
                 .shortest = days{28},
                 .longest = days{31}});
  out.push_back({.step = mov::view::MonthStep{3},
                 .shortest = days{90},
                 .longest = days{92}});
  out.push_back({.step = mov::view::MonthStep{6},
                 .shortest = days{181},
                 .longest = days{184}});
  for (const int y :
       {1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10'000}) {
    out.push_back({.step = mov::view::MonthStep{12 * y},
                   .shortest = days{365} * y,
                   .longest = days{366} * y});
  }
  return out;
}

/// The room a step's labels need, by the header's rule.
[[nodiscard]] inline double step_spacing_px(
    const mov::view::TimeLabelSpacing& spacing, const TimeStep& step) {
  if (std::holds_alternative<mov::view::ClockStep>(step)) {
    return std::max(spacing.time_px, spacing.day_px);
  }
  return std::holds_alternative<mov::view::DayStep>(step) ? spacing.day_px
                                                          : spacing.month_px;
}

[[nodiscard]] inline mov::view::TickSpace step_space(
    const mov::view::TimeAxisSpace& space, const TimeStep& step) {
  return {.extent_px = space.extent_px,
          .min_spacing_px = step_spacing_px(space.spacing, step)};
}

/// Whether the axis has room for a label of each kind.
[[nodiscard]] inline bool has_room(const mov::view::TimeAxisSpace& space) {
  const std::array kinds{space.spacing.time_px, space.spacing.day_px,
                         space.spacing.month_px};
  return std::ranges::all_of(kinds, [&](double px) {
    return mov::view::tick_intervals(
               {.extent_px = space.extent_px, .min_spacing_px = px}) > 0;
  });
}

/// The least time between two ticks of each kind of step.
struct ScanGaps {
  std::chrono::milliseconds clock;
  std::chrono::milliseconds day;
  std::chrono::milliseconds month;

  [[nodiscard]] std::chrono::milliseconds of(const TimeStep& step) const {
    if (std::holds_alternative<mov::view::ClockStep>(step)) {
      return clock;
    }
    return std::holds_alternative<mov::view::DayStep>(step) ? day : month;
  }
};

struct AskedStep {
  TimeStep step;
  std::size_t shorter;  ///< how many of scan_steps come before it
};

/// The step the header asks for when ticks must be `gaps` apart in a window
/// of `width`, before looking for ticks.
[[nodiscard]] inline AskedStep asked_step(std::span<const ScanStep> steps,
                                          const ScanGaps& gaps,
                                          std::chrono::milliseconds width) {
  std::size_t i = 0;
  while (i < steps.size() and steps[i].shortest < gaps.of(steps[i].step)) {
    ++i;
  }
  if (i == steps.size()) {
    return {.step = steps.back().step, .shorter = i};
  }
  if (i == 0 or steps[i].longest <= width) {
    return {.step = steps[i].step, .shorter = i};
  }
  int times = 1;
  while (steps[i - 1].shortest * times < gaps.of(steps[i - 1].step)) {
    if (steps[i - 1].shortest * times >= steps[i].shortest) {
      return {.step = steps[i].step, .shorter = i};
    }
    ++times;
  }
  TimeStep below = steps[i - 1].step;
  if (auto* c = std::get_if<mov::view::ClockStep>(&below)) {
    c->length *= times;
  } else if (auto* d = std::get_if<mov::view::DayStep>(&below)) {
    d->count *= times;
  } else {
    std::get<mov::view::MonthStep>(below).count *= times;
  }
  return {.step = below, .shorter = i};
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

/// Every such tick, by scanning the local days that can start one and the
/// window can touch and, for a clock step, their local times. For a step of
/// scan_steps or asked_step, and windows inside the calendar.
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
  const bool by_month = std::holds_alternative<mov::view::MonthStep>(step);
  const auto next = [by_month](local_days day) {
    const year_month_day ymd{day};
    return by_month ? local_days{(ymd.year() / ymd.month() + months{1}) / 1}
                    : day + days{1};
  };
  std::vector<Candidate> out;
  for (local_days day = first_day; day <= last_day; day = next(day)) {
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
    for (minutes time{0}; time < days{1}; time += clock->length) {
      const LocalTime l = LocalTime{day} + time;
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

/// The most a tick's x is off by rounding.
[[nodiscard]] inline double x_rounding(mov::view::TickSpace space) {
  return 16.0 * std::numeric_limits<double>::epsilon() * space.extent_px;
}

/// What time_ticks answered, or what a test says a wrong one would.
struct Answer {
  std::optional<TimeStep> step;
  std::vector<TimeTick> ticks;
};

[[nodiscard]] inline Answer answer_of(const mov::view::TimeTicks& got) {
  return {.step = got.step(),
          .ticks = {got.ticks().begin(), got.ticks().end()}};
}

/// The room two ticks keep, less the rounding of their x.
[[nodiscard]] inline double least_gap_px(mov::view::TickSpace space) {
  return space.min_spacing_px - x_rounding(space);
}

/// Whether two adjacent ticks read the same, but for the one exception: b
/// skipped into a day that had its first instant before a.
[[nodiscard]] inline bool read_the_same(const TimeTick& a, const TimeTick& b,
                                        const ZoneOffsets& zone) {
  if (a.label != b.label or
      reference_label(a, zone) != reference_label(b, zone)) {
    return false;
  }
  const auto date = [&zone](const TimeTick& t) {
    return std::chrono::floor<std::chrono::days>(zone.local(t.at));
  };
  const auto start = scan_first_instant(scan_periods(zone), date(b));
  return date(a) == date(b) or not start or a.at < *start;
}

/// The properties that hold for every window, space and table.
[[nodiscard]] inline std::optional<std::string_view> shape_violation(
    core::TimeRange window, const mov::view::TimeAxisSpace& space,
    const ZoneOffsets& zone, const Answer& got) {
  if (got.step.has_value() == got.ticks.empty()) {
    return "a step without ticks, or ticks without a step";
  }
  if (not got.step) {
    return std::nullopt;
  }
  if (not has_room(space)) {
    return "ticks without room for every kind of label";
  }
  const mov::view::TickSpace own = step_space(space, *got.step);
  if (got.ticks.size() > mov::view::tick_intervals(own) + 1) {
    return "too many ticks";
  }
  for (const TimeTick& t : got.ticks) {
    if (not window.contains(t.at)) {
      return "a tick outside the window";
    }
    const bool on_axis = t.x >= 0.0 and t.x <= space.extent_px;
    if (not on_axis) {
      return "x outside the axis";
    }
    if (t.offset and (t.label != TickLabel::time or
                      *t.offset != zone.clock_at(t.at).offset)) {
      return "a wrong offset";
    }
  }
  const double room = least_gap_px(own);
  for (std::size_t i = 1; i < got.ticks.size(); ++i) {
    const TimeTick& a = got.ticks[i - 1];
    const TimeTick& b = got.ticks[i];
    if (b.at <= a.at) {
      return "ticks out of order";
    }
    if (b.x - a.x < room) {
      return "ticks closer than their labels need";
    }
    if (read_the_same(a, b, zone)) {
      return "adjacent labels read the same";
    }
  }
  return std::nullopt;
}

/// The most steps of a window that the checks below scan. The step asked
/// for makes at most about max_tick_intervals of them.
inline constexpr std::int64_t max_scanned_steps = 10'000;

/// The least time between two ticks in `space`, to within a millisecond: the
/// rule rounds it up, from another double.
[[nodiscard]] inline std::array<std::chrono::milliseconds, 3> possible_gaps(
    std::chrono::milliseconds width, mov::view::TickSpace space) {
  // Past max_tick_intervals the ticks share the axis among intervals + 1.
  const auto parts = static_cast<double>(mov::view::tick_intervals(space) + 1);
  const std::chrono::milliseconds gap{std::llround(std::ceil(
      static_cast<double>(width.count()) *
      std::max(space.min_spacing_px / space.extent_px, 1.0 / parts)))};
  constexpr std::chrono::milliseconds one{1};
  return {gap, gap - one, gap + one};
}

/// The steps the header may ask for, over every rounding of the gaps.
[[nodiscard]] inline std::vector<AskedStep> asked_steps(
    std::span<const ScanStep> steps, std::chrono::milliseconds width,
    const mov::view::TimeAxisSpace& space) {
  const auto gaps_for = [&](const TimeStep& step) {
    return possible_gaps(width, step_space(space, step));
  };
  const auto clock_gaps = gaps_for(mov::view::ClockStep{});
  const auto day_gaps = gaps_for(mov::view::DayStep{});
  const auto month_gaps = gaps_for(mov::view::MonthStep{});
  std::vector<AskedStep> out;
  for (const auto clock : clock_gaps) {
    for (const auto day : day_gaps) {
      for (const auto month : month_gaps) {
        const AskedStep asked = asked_step(
            steps, {.clock = clock, .day = day, .month = month}, width);
        if (std::ranges::find(out, asked.step, &AskedStep::step) == out.end()) {
          out.push_back(asked);
        }
      }
    }
  }
  return out;
}

/// What is wrong with the step, by the header's rule for it; the scans are
/// at most max_scanned_steps long whatever the answer. The axis has room.
[[nodiscard]] inline std::optional<std::string_view> step_violation(
    core::TimeRange window, const mov::view::TimeAxisSpace& space,
    std::span<const ScanPeriod> periods, const std::optional<TimeStep>& got) {
  const std::chrono::milliseconds width = window.end() - window.begin();
  const std::vector<ScanStep> steps = scan_steps();
  const std::vector<AskedStep> asked = asked_steps(steps, width, space);
  if (got and std::ranges::find(asked, *got, &AskedStep::step) != asked.end()) {
    return std::nullopt;
  }
  const auto missed = [&](const TimeStep& step) {
    return scan_candidates(window, step, periods).empty();
  };
  if (std::ranges::none_of(asked, missed, &AskedStep::step)) {
    return "not the step asked for, which has a tick";
  }
  // So it is the largest shorter one of the list with a tick, if any has.
  for (const AskedStep& a : asked) {
    if (not missed(a.step)) {
      continue;
    }
    std::optional<TimeStep> largest;
    for (std::size_t i = a.shorter; i > 0 and not largest; --i) {
      const ScanStep& shorter = steps[i - 1];
      if (width / shorter.shortest > max_scanned_steps) {
        return "a window of so many steps has a tick";
      }
      if (not missed(shorter.step)) {
        largest = shorter.step;
      }
    }
    if (got == largest) {
      return std::nullopt;
    }
  }
  return "not the largest shorter step with a tick";
}

/// The step is the one asked for, and the ticks are the scan's candidates,
/// each at its x, all of them except those closer than the step's spacing to
/// a tick of at least their rank. For windows inside the calendar.
[[nodiscard]] inline std::optional<std::string_view> ticks_violation(
    core::TimeRange window, const mov::view::TimeAxisSpace& space,
    const ZoneOffsets& zone, const Answer& got) {
  if (const auto shape = shape_violation(window, space, zone, got)) {
    return shape;
  }
  if (not has_room(space)) {
    return std::nullopt;
  }
  const std::vector<ScanPeriod> periods = scan_periods(zone);
  if (const auto step = step_violation(window, space, periods, got.step)) {
    return step;
  }
  if (not got.step) {
    return std::nullopt;
  }
  const mov::view::TickSpace own = step_space(space, *got.step);
  const std::vector<Candidate> candidates =
      scan_candidates(window, *got.step, periods);
  const double width =
      static_cast<double>((window.end() - window.begin()).count());
  const auto x_of = [&](const Candidate& c) {
    return static_cast<double>((c.at - window.begin()).count()) / width *
           space.extent_px;
  };
  for (const TimeTick& t : got.ticks) {
    const auto it = std::ranges::find(candidates, t.at, &Candidate::at);
    if (it == candidates.end() or it->label != t.label or
        it->repeated != t.offset.has_value()) {
      return "a tick the step does not have";
    }
    if (not(std::abs(t.x - x_of(*it)) <= x_rounding(own))) {
      return "a tick beside its x";
    }
  }
  const auto parts = static_cast<double>(mov::view::tick_intervals(own) + 1);
  // The rule rounds the spacing up to a whole millisecond. So a tick missing
  // at exactly the spacing passes here; the examples cover that.
  const double reach = std::max(own.min_spacing_px, space.extent_px / parts) +
                       x_rounding(own) + (2.0 * space.extent_px / width);
  for (const Candidate& c : candidates) {
    const bool accounted =
        std::ranges::any_of(got.ticks, [&](const TimeTick& t) {
          return t.at == c.at or
                 (t.label >= c.label and std::abs(t.x - x_of(c)) < reach);
        });
    if (not accounted) {
      return "a tick is missing";
    }
  }
  return std::nullopt;
}

}  // namespace mov::test::view
