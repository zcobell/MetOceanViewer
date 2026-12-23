// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/time_ticks.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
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

// A step of the ladder and the length of its shortest instance where no
// transition falls in it.
struct Rung {
  TimeStep step;
  Duration shortest;
};

constexpr Rung every(std::chrono::minutes length) noexcept {
  return {.step = ClockStep{length}, .shortest = length};
}
constexpr Rung every(days count) noexcept {
  return {.step = DayStep{static_cast<int>(count.count())}, .shortest = count};
}
constexpr Rung every_months(int count, days shortest) noexcept {
  return {.step = MonthStep{count}, .shortest = shortest};
}
constexpr Rung every_years(int count) noexcept {
  return every_months(count * months_per_year, days{365} * count);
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
    every_months(1, days{28}),
    every_months(3, days{90}),   // January to March
    every_months(6, days{181}),  // January to June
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

// ceil(a / b) for b >= 1.
constexpr std::int64_t ceil_div(std::int64_t a, std::int64_t b) noexcept {
  return (a / b) + (a % b > 0 ? 1 : 0);
}

// Months since January of year 0.
constexpr std::int64_t month_number(std::chrono::year_month_day date) noexcept {
  return (std::int64_t{int{date.year()}} * months_per_year) +
         std::int64_t{unsigned{date.month()}} - 1;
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
            const std::int64_t month = k * s.count;
            const std::int64_t year =
                -ceil_div(-month, months_per_year);  // floor
            return LocalTime{
                local_days{std::chrono::year{static_cast<int>(year)} /
                           std::chrono::month{static_cast<unsigned>(
                               month - (year * months_per_year) + 1)} /
                           1}};
          },
      },
      step);
}

// The least k whose grid time is not before l.
constexpr std::int64_t grid_index(TimeStep step, LocalTime l) {
  const local_days midnight = std::chrono::ceil<days>(l);
  return std::visit(
      core::Overloaded{
          [l](ClockStep s) noexcept {
            return ceil_div(l.time_since_epoch().count(),
                            Duration{s.length}.count());
          },
          [midnight](DayStep s) noexcept {
            return ceil_div(midnight.time_since_epoch().count(), s.count);
          },
          [midnight](MonthStep s) noexcept {
            const std::chrono::year_month_day date{midnight};
            const bool started = date.day() != std::chrono::day{1};
            return ceil_div(month_number(date) + (started ? 1 : 0), s.count);
          },
      },
      step);
}

constexpr bool on_grid(TimeStep step, LocalTime l) {
  return grid_time(step, grid_index(step, l)) == l;
}

// What a day that starts a tick is called: a clock step names the day.
constexpr TickLabel day_label(TimeStep step) noexcept {
  const auto* months = std::get_if<MonthStep>(&step);
  if (months == nullptr) {
    return TickLabel::day;
  }
  return months->count < months_per_year ? TickLabel::month : TickLabel::year;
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
  return Duration{std::max(
      detail::saturated_int64(std::ceil(gap_ms)),
      ceil_div(width.count(), static_cast<std::int64_t>(intervals) + 1))};
}

// A part of the window with one offset: clocks run from `from` to `to`.
struct Stretch {
  Time begin;
  LocalTime from;
  LocalTime to;
};

std::vector<Stretch> stretches_of(core::TimeRange window,
                                  const ZoneOffsets& zone) {
  const auto changes = zone.transitions();
  const auto first = std::ranges::upper_bound(
      changes, window.begin(), std::ranges::less{}, &Transition::at);
  const auto last = std::ranges::lower_bound(
      first, changes.end(), window.end(), std::ranges::less{}, &Transition::at);
  std::vector<Time> edges;
  edges.reserve(static_cast<std::size_t>(std::ranges::distance(first, last)) +
                2);
  edges.push_back(window.begin());
  std::ranges::transform(first, last, std::back_inserter(edges),
                         &Transition::at);
  edges.push_back(window.end());
  return core::to_vector(std::views::iota(std::size_t{1}, edges.size()) |
                         std::views::transform([&](std::size_t i) {
                           const LocalTime from = zone.local(edges[i - 1]);
                           return Stretch{
                               .begin = edges[i - 1],
                               .from = from,
                               .to = from + (edges[i] - edges[i - 1])};
                         }));
}

// The lengths of local time skipped inside the window, each once.
std::vector<Duration> skips_between(std::span<const Stretch> stretches) {
  std::vector<Duration> skips;
  for (std::size_t i = 1; i < stretches.size(); ++i) {
    if (stretches[i].from > stretches[i - 1].to) {
      skips.push_back(stretches[i].from - stretches[i - 1].to);
    }
  }
  std::ranges::sort(skips);
  const auto repeats = std::ranges::unique(skips);
  skips.erase(repeats.begin(), repeats.end());
  return skips;
}

// The shortest a rung's step gets in the window. Across a skip of g the
// two ticks around it are a multiple of the step apart on the clock and g
// less in time, so they are never closer than step - g mod step.
Duration shortest_instance(const Rung& rung,
                           std::span<const Duration> skips) noexcept {
  const auto lost = skips | std::views::transform([&rung](Duration skip) {
                      return skip % rung.shortest;
                    });
  const auto most = std::ranges::max_element(lost);
  return rung.shortest - (most != lost.end() ? *most : Duration::zero());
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

// The step's ticks, spaced. Walking the clock stretch by stretch gives them
// in the order of time, with a skipped local time never met and a repeated
// one met once per offset.
std::vector<PlacedLabel> walk(std::span<const Stretch> stretches, TimeStep step,
                              Duration gap, const ZoneOffsets& zone) {
  const bool by_clock = std::holds_alternative<ClockStep>(step);
  const TickLabel label = day_label(step);
  SpacedTicks out{gap};
  for (const Stretch& s : stretches) {
    // A transition past midnight starts its day here.
    const local_days today = std::chrono::floor<days>(s.from);
    if ((by_clock or on_grid(step, today)) and
        zone.first_instant(today) == s.begin) {
      out.add({.at = s.begin, .label = label});
    }
    for (const std::int64_t k :
         std::views::iota(grid_index(step, s.from), grid_index(step, s.to))) {
      const LocalTime l = grid_time(step, k);
      const Time at = s.begin + (l - s.from);
      const local_days day = std::chrono::floor<days>(l);
      if (l == day and zone.first_instant(day) == at) {
        out.add({.at = at, .label = label});
      } else if (by_clock) {
        out.add({.at = at, .label = TickLabel::time});
      }
    }
  }
  return std::move(out).take();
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

TimeTicks time_ticks(core::TimeRange window, TickSpace space,
                     const ZoneOffsets& zone) {
  const std::size_t intervals = tick_intervals(space);
  const auto part = calendar_part(window);
  if (intervals == 0 or not part) {
    return TimeTicks{ladder.back().step, {}};
  }
  const Duration gap = least_gap(window, space, intervals);
  const std::vector<Stretch> stretches = stretches_of(*part, zone);
  const std::vector<Duration> skips = skips_between(stretches);
  const auto fits = std::ranges::find_if(ladder, [&](const Rung& rung) {
    return shortest_instance(rung, skips) >= gap;
  });
  // The step that fits, or the longest; then down to one with a tick.
  auto rung = fits != ladder.end() ? fits : std::prev(ladder.end());
  std::vector<PlacedLabel> placed = walk(stretches, rung->step, gap, zone);
  for (auto lower = rung; placed.empty() and lower != ladder.begin();) {
    --lower;
    placed = walk(stretches, lower->step, gap, zone);
    rung = placed.empty() ? rung : lower;
  }

  const auto width =
      static_cast<double>(detail::distance(window.begin(), window.end()));
  return TimeTicks{
      rung->step,
      core::to_vector(placed | std::views::transform([&](PlacedLabel tick) {
                        const auto from_start = static_cast<double>(
                            detail::distance(window.begin(), tick.at));
                        return TimeTick{
                            .at = tick.at,
                            .x = from_start / width * space.extent_px,
                            .label = tick.label,
                            .offset = offset_of(tick, zone)};
                      }))};
}

}  // namespace mov::view
