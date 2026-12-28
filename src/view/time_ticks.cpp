// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/time_ticks.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/finite.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/windows.hpp"
#include "mov/view/tick_space.hpp"
#include "mov/view/time_steps.hpp"
#include "mov/view/zone_offsets.hpp"
#include "saturated.hpp"

namespace mov::view {

namespace {

using core::Time;
using Duration = Time::duration;
using std::chrono::days;
using std::chrono::local_days;

constexpr int months_per_year = 12;
constexpr Duration one_day = days{1};

// A step of the ladder, a length none of its instances is shorter than and
// one none is longer than, where no transition falls in it. Exact up to a
// year; from there 365 and 366 days a year.
struct Rung {
  TimeStep step;
  Duration shortest;
  Duration longest;
};

constexpr Rung every(std::chrono::minutes length) noexcept {
  return {.step = ClockStep{length}, .shortest = length, .longest = length};
}
constexpr Rung every(days count) noexcept {
  return {.step = DayStep{static_cast<int>(count.count())},
          .shortest = count,
          .longest = count};
}
constexpr Rung every_months(int count, days shortest, days longest) noexcept {
  return {.step = MonthStep{count}, .shortest = shortest, .longest = longest};
}
constexpr Rung every_years(int count) noexcept {
  return every_months(count * months_per_year, days{365} * count,
                      days{366} * count);
}

constexpr std::array ladder{
    every(std::chrono::minutes{1}),
    every(std::chrono::minutes{5}),
    every(std::chrono::minutes{15}),
    every(std::chrono::minutes{30}),
    every(std::chrono::hours{1}),
    every(std::chrono::hours{3}),
    every(std::chrono::hours{6}),
    every(std::chrono::hours{12}),
    every(days{1}),
    every(days{2}),
    every(days{7}),
    every(days{14}),
    every_months(1, days{28}, days{31}),
    // From January the shortest, from July the longest.
    every_months(3, days{90}, days{92}),
    every_months(6, days{181}, days{184}),
    every_years(1),
    every_years(2),
    every_years(5),
    every_years(10),
    every_years(20),
    every_years(50),
    every_years(100),
    every_years(200),
    every_years(500),
    every_years(1'000),
    every_years(2'000),
    every_years(5'000),
    every_years(10'000),
};

constexpr TimeStep multiple_of(TimeStep step, int m) {
  return std::visit(
      core::Overloaded{
          [m](ClockStep s) noexcept {
            return TimeStep{ClockStep{s.length * m}};
          },
          [m](DayStep s) noexcept { return TimeStep{DayStep{s.count * m}}; },
          [m](MonthStep s) noexcept {
            return TimeStep{MonthStep{s.count * m}};
          },
      },
      step);
}

constexpr bool divides_a_day(TimeStep step) noexcept {
  const auto* clock = std::get_if<ClockStep>(&step);
  return clock == nullptr or one_day % Duration{clock->length} == Duration{0};
}

// How many of `below` make one of at least `gap`.
constexpr int count_in(Duration gap, const Rung& below) noexcept {
  return static_cast<int>(
      detail::ceil_div(gap.count(), below.shortest.count()));
}

// What step_for relies on: the first rung that fits is the smallest, and a
// multiple of a clock step up to the next rung divides a day too.
static_assert(std::ranges::is_sorted(ladder, std::ranges::less{},
                                     &Rung::shortest));
static_assert([] {
  for (std::size_t i = 1; i < ladder.size(); ++i) {
    for (int m = 1; m <= count_in(ladder.at(i).shortest, ladder.at(i - 1));
         ++m) {
      if (not divides_a_day(multiple_of(ladder.at(i - 1).step, m))) {
        return false;
      }
    }
  }
  return true;
}());

constexpr std::chrono::year_month month_zero =
    std::chrono::year{0} / std::chrono::January;

// Months since January of year 0.
constexpr std::int64_t month_number(std::chrono::year_month_day date) noexcept {
  return ((date.year() / date.month()) - month_zero).count();
}

// The k-th local time of each step's grid, k from the epoch (year 0 for
// months): absolute, so a pan does not move it. Midnights for calendar steps.
constexpr LocalTime grid_time(TimeStep step, std::int64_t k) {
  return std::visit(
      core::Overloaded{
          [k](ClockStep s) noexcept {
            return LocalTime{Duration{s.length}.count() * Duration{k}};
          },
          [k](DayStep s) noexcept {
            return LocalTime{one_day * (k * s.count)};
          },
          [k](MonthStep s) noexcept {
            using std::chrono::months;  // of 32 bits on MSVC and libc++
            const auto month = std::chrono::duration_cast<months>(
                std::chrono::duration<std::int64_t, months::period>{k *
                                                                    s.count});
            return LocalTime{local_days{(month_zero + month) / 1}};
          },
      },
      step);
}

// The least k whose grid time is not before l.
constexpr std::int64_t grid_index(TimeStep step, LocalTime l) {
  const local_days midnight = std::chrono::ceil<days>(l);
  return std::visit(core::Overloaded{
                        [l](ClockStep s) noexcept {
                          return detail::ceil_div(l.time_since_epoch().count(),
                                                  Duration{s.length}.count());
                        },
                        [midnight](DayStep s) noexcept {
                          return detail::ceil_div(
                              midnight.time_since_epoch().count(), s.count);
                        },
                        [midnight](MonthStep s) noexcept {
                          const std::chrono::year_month_day date{midnight};
                          const bool started =
                              date.day() != std::chrono::day{1};
                          return detail::ceil_div(
                              month_number(date) + (started ? 1 : 0), s.count);
                        },
                    },
                    step);
}

// By remainder: the grid's next date may be past the last year.
constexpr bool on_grid(TimeStep step, LocalTime l) {
  const local_days day = std::chrono::floor<days>(l);
  return std::visit(
      core::Overloaded{
          [l](ClockStep s) noexcept {
            return l.time_since_epoch() % Duration{s.length} == Duration{0};
          },
          [l, day](DayStep s) noexcept {
            return l == day and day.time_since_epoch().count() % s.count == 0;
          },
          [l, day](MonthStep s) noexcept {
            const std::chrono::year_month_day date{day};
            return l == day and date.day() == std::chrono::day{1} and
                   month_number(date) % s.count == 0;
          },
      },
      step);
}

// What a day that starts a tick is called: a clock step names the day.
constexpr TickLabel day_label(TimeStep step) noexcept {
  const auto* months = std::get_if<MonthStep>(&step);
  if (months == nullptr) {
    return TickLabel::day;
  }
  return months->count % months_per_year == 0 ? TickLabel::year
                                              : TickLabel::month;
}

// The window cut to the years std::chrono::year names, less two days at
// each end for the offsets, so every local time in it has a date. nullopt
// for a window outside them. Every sum below stays far inside int64.
std::optional<core::TimeRange> calendar_part(core::TimeRange window) noexcept {
  constexpr days margin{2};
  constexpr Time first{
      Duration{(core::DayRange::earliest_day + margin).time_since_epoch()}};
  constexpr Time last{
      Duration{(core::DayRange::latest_day - margin).time_since_epoch()}};
  const auto part = core::TimeRange::make(std::max(window.begin(), first),
                                          std::min(window.end(), last));
  return part ? std::optional{*part} : std::nullopt;
}

// The least time between two ticks: min_spacing_px of the window's width,
// rounded up to a millisecond. At least width / (intervals + 1), whatever
// the rounding, so at most intervals + 1 ticks fit in the window.
Duration least_gap(core::TimeRange window, TickSpace space,
                   std::size_t intervals) noexcept {
  const Duration width = step_between(window.begin(), window.end());
  const auto width_ms = static_cast<double>(width.count());
  // Multiplied first, which is exact for whole pixels; divided first where
  // that overflows.
  const double product = width_ms * space.min_spacing_px;
  const double gap_ms =
      core::is_finite(product)
          ? product / space.extent_px
          : width_ms * (space.min_spacing_px / space.extent_px);
  return Duration{
      std::max(detail::saturated_int64(std::ceil(gap_ms)),
               detail::ceil_div(width.count(),
                                static_cast<std::int64_t>(intervals) + 1))};
}

// The least time between two ticks of a step, by what its ticks are called.
struct Gaps {
  Duration clock;
  Duration day;
  Duration month;

  [[nodiscard]] Duration of(TimeStep step) const {
    return std::visit(core::Overloaded{
                          [this](ClockStep) { return clock; },
                          [this](DayStep) { return day; },
                          [this](MonthStep) { return month; },
                      },
                      step);
  }
};

// nullopt when the axis has no room for a label of some kind, or one is not
// measured.
std::optional<Gaps> gaps_of(core::TimeRange window,
                            const TimeAxisSpace& space) noexcept {
  const auto gap = [&](double spacing_px) -> std::optional<Duration> {
    const TickSpace own{.extent_px = space.extent_px,
                        .min_spacing_px = spacing_px};
    const std::size_t intervals = tick_intervals(own);
    return intervals == 0 ? std::nullopt
                          : std::optional{least_gap(window, own, intervals)};
  };
  const auto time = gap(space.spacing.time_px);
  const auto day = gap(space.spacing.day_px);
  const auto month = gap(space.spacing.month_px);
  if (not time or not day or not month) {
    return std::nullopt;
  }
  // A step of the clock names the days too.
  return Gaps{.clock = std::max(*time, *day), .day = *day, .month = *month};
}

struct ChosenStep {
  TimeStep step;
  // The ladder's steps before it.
  std::span<const Rung> shorter;
};

// The step whose labels fit in a window of `width`, by lengths alone, so that
// a pan keeps it.
ChosenStep step_for(const Gaps& gaps, Duration width) {
  const auto fits = std::ranges::find_if(ladder, [&gaps](const Rung& rung) {
    return rung.shortest >= gaps.of(rung.step);
  });
  const std::span<const Rung> shorter{ladder.begin(), fits};
  if (fits == ladder.end()) {
    return {.step = ladder.back().step, .shorter = shorter};
  }
  if (fits == ladder.begin() or fits->longest <= width) {
    return {.step = fits->step, .shorter = shorter};
  }
  // It could miss the window. The multiple is under two gaps long, so with
  // room for two labels it hardly can. A day's label may need more room than a
  // month has days, and then the multiple would be the longer of the two.
  const Rung& below = shorter.back();
  const int multiple = count_in(gaps.of(below.step), below);
  return {.step = multiple <= count_in(fits->shortest, below)
                      ? multiple_of(below.step, multiple)
                      : fits->step,
          .shorter = shorter};
}

// A part of the window with one offset: clocks run from `from` to `to`.
struct Stretch {
  Time begin;
  LocalTime from;
  LocalTime to;
};

std::vector<Stretch> stretches_of(core::TimeRange window,
                                  const ZoneOffsets& zone) {
  const auto changes = zone.changes_inside(window);
  std::vector<Time> edges;
  edges.reserve(changes.size() + 2);
  edges.push_back(window.begin());
  std::ranges::transform(changes, std::back_inserter(edges), &Transition::at);
  edges.push_back(window.end());
  return core::to_vector(std::views::zip(edges, edges | std::views::drop(1)) |
                         std::views::transform([&zone](const auto& pair) {
                           const auto& [begin, end] = pair;
                           const LocalTime from = zone.local(begin);
                           return Stretch{.begin = begin,
                                          .from = from,
                                          .to = from + (end - begin)};
                         }));
}

struct PlacedLabel {
  Time at;
  TickLabel label;
};

// Keeps ticks, given in the order of time, at least `gap` apart: a closer
// one is dropped unless it outranks the last kept, which it replaces.
class SpacedTicks {
 public:
  explicit SpacedTicks(Duration gap) noexcept : gap_{gap} {}

  void add(PlacedLabel tick) {
    if (kept_.empty() or tick.at - kept_.back().at >= gap_) {
      kept_.push_back(tick);
    } else if (tick.label > kept_.back().label) {
      kept_.back() = tick;
    }
  }

  [[nodiscard]] std::vector<PlacedLabel> take() && noexcept {
    return std::move(kept_);
  }

 private:
  Duration gap_;
  std::vector<PlacedLabel> kept_;
};

// What the step's tick at `l` in this stretch is called; nullopt where it
// has none. Only a midnight or a stretch's start can be a day's first
// instant.
std::optional<TickLabel> label_at(TimeStep step, const Stretch& s, LocalTime l,
                                  const ZoneOffsets& zone) {
  const bool by_clock = std::holds_alternative<ClockStep>(step);
  const local_days day = std::chrono::floor<days>(l);
  if ((l == day or l == s.from) and (by_clock or on_grid(step, day)) and
      zone.first_instant(day) == s.begin + (l - s.from)) {
    return day_label(step);
  }
  return by_clock and on_grid(step, l) ? std::optional{TickLabel::time}
                                       : std::nullopt;
}

// The step's ticks, spaced: those of each stretch, its start and then the
// grid after it. That is the order of time, with a skipped local time never
// met and a repeated one met once per offset.
std::vector<PlacedLabel> spaced_ticks(std::span<const Stretch> stretches,
                                      TimeStep step, Duration gap,
                                      const ZoneOffsets& zone) {
  SpacedTicks out{gap};
  for (const Stretch& s : stretches) {
    const auto place = [&](LocalTime l) {
      if (const auto label = label_at(step, s, l, zone)) {
        out.add({.at = s.begin + (l - s.from), .label = *label});
      }
    };
    place(s.from);
    for (const std::int64_t k : std::views::iota(
             grid_index(step, s.from + Duration{1}), grid_index(step, s.to))) {
      place(grid_time(step, k));
    }
  }
  return std::move(out).take();
}

struct SteppedLabels {
  TimeStep step;
  std::vector<PlacedLabel> placed;
};

// The ticks of the chosen step, or of the longest shorter one that has any;
// nullopt when none has.
std::optional<SteppedLabels> labels_from(const ChosenStep& chosen,
                                         std::span<const Stretch> stretches,
                                         const Gaps& gaps,
                                         const ZoneOffsets& zone) {
  const auto labels = [&](TimeStep s) -> std::optional<SteppedLabels> {
    std::vector<PlacedLabel> placed =
        spaced_ticks(stretches, s, gaps.of(s), zone);
    return placed.empty() ? std::nullopt
                          : std::optional{SteppedLabels{
                                .step = s, .placed = std::move(placed)}};
  };
  if (auto wanted = labels(chosen.step)) {
    return wanted;
  }
  for (const Rung& rung : chosen.shorter | std::views::reverse) {
    if (auto smaller = labels(rung.step)) {
      return smaller;
    }
  }
  return std::nullopt;
}

// The offset a label needs: that of a clock time read more than once.
std::optional<std::chrono::seconds> offset_of(PlacedLabel tick,
                                              const ZoneOffsets& zone) {
  const bool repeated =
      tick.label == TickLabel::time and
      std::holds_alternative<Ambiguous>(zone.instants(zone.local(tick.at)));
  return repeated ? std::optional{zone.clock_at(tick.at).offset} : std::nullopt;
}

}  // namespace

TimeTicks time_ticks(core::TimeRange window, const TimeAxisSpace& space,
                     const ZoneOffsets& zone) {
  const auto gaps = gaps_of(window, space);
  const auto part = calendar_part(window);
  if (not gaps or not part) {
    return TimeTicks{};
  }
  const ChosenStep chosen =
      step_for(*gaps, step_between(window.begin(), window.end()));
  const auto labels =
      labels_from(chosen, stretches_of(*part, zone), *gaps, zone);
  if (not labels) {
    return TimeTicks{};
  }
  return TimeTicks{
      labels->step,
      core::to_vector(
          labels->placed | std::views::transform([&](PlacedLabel tick) {
            return TimeTick{
                .at = tick.at,
                .x = detail::fraction_in(window, tick.at) * space.extent_px,
                .label = tick.label,
                .offset = offset_of(tick, zone)};
          }))};
}

}  // namespace mov::view
