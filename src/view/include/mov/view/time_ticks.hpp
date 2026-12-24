// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/time.hpp"
#include "mov/view/tick_space.hpp"
#include "mov/view/zone_offsets.hpp"

/// The ticks of the chart's time axis, on round local times of the display
/// zone (docs/chart-design.md section 5.5). `app` words the labels; the
/// time axis, the grid and the painter draw the same ticks.
namespace mov::view {

/// What a tick's label names, and its rank: where two ticks are too close,
/// the higher one stays. The wording is app's: "14:00", "Nov 3",
/// "Nov 2024", "2024".
enum class TickLabel : std::uint8_t { time, day, month, year };

/// A step of the clock: ticks where the local time of day is a multiple of
/// it. Divides a day.
struct ClockStep {
  std::chrono::minutes length;
  friend constexpr bool operator==(ClockStep, ClockStep) = default;
};

/// Ticks at the start of every `count`-th local day, counted from
/// 1970-01-01.
struct DayStep {
  int count;
  friend constexpr bool operator==(DayStep, DayStep) = default;
};

/// Ticks at the start of every `count`-th month, counted from January of
/// year 0. A step in years is 12 months times its years.
struct MonthStep {
  int count;
  friend constexpr bool operator==(MonthStep, MonthStep) = default;
};

using TimeStep = std::variant<ClockStep, DayStep, MonthStep>;

struct TimeTick {
  core::Time at;
  /// Pixels from the window's start, in [0, extent_px].
  double x;
  TickLabel label;
  /// Set exactly on a `time` tick whose local time occurs more than once: the
  /// offset at `at`. The label must then say which one it is, by the
  /// abbreviation or by this offset: ZoneOffsets::names_tell_apart is the
  /// rule.
  std::optional<std::chrono::seconds> offset;

  friend constexpr bool operator==(const TimeTick&, const TimeTick&) = default;
};

class TimeTicks;

/// The ticks of `window` in the zone.
///
/// **Step.** 1, 5, 15 or 30 minutes; 1, 3, 6 or 12 hours; 1, 2, 7 or 14
/// days; 1, 3 or 6 months; 1, 2 or 5 times a power of ten years, up to
/// 10,000. It is the smallest that is at least min_spacing_px long (a month
/// counts 28 days, a year 365), and the longest when none is. If that step
/// can be longer than the window, which takes room for fewer than five
/// labels, it is instead the least multiple of the step below that is long
/// enough: 4 days rather than 7. So it depends on the window's width alone
/// and does not change under a pan, not even over a clock change.
///
/// Only when that step has no tick in the window is a smaller one of the
/// list taken, the largest that has; its labels may move under a pan. This
/// takes room for one label or two, or a transition that skips the tick. No
/// step is below a minute, because a label is not, so a window under a
/// minute may have no tick.
///
/// **Ticks** sit on absolute local times (see the steps), never on the
/// window's start, so they keep their places under a pan:
/// - a clock time that is skipped has no tick, and one that occurs twice
///   has two, each with its offset;
/// - a day, a month or a year is ticked at its first instant, midnight or
///   the first time after it that exists; a day that is skipped whole has
///   none, and the next day is not ticked in its place;
/// - between clock ticks every day's first instant is ticked as a `day`, so
///   a change of day is always named.
///
/// **Spacing.** Two ticks are at least min_spacing_px apart (less the
/// rounding of x), and at least 1 / (max_tick_intervals + 1) of the axis.
/// One that would be closer, as after a skipped hour, is dropped, unless its
/// label outranks the one before it, which goes instead.
///
/// So two adjacent labels, worded by the rule above, never read the same in
/// any zone's real history. They can only in a table that sets clocks back
/// into the day before and then forward again past midnight: the day has had
/// its tick by then.
///
/// The ticks increase strictly in time, lie in the half-open window and
/// number at most tick_intervals(space) + 1; none when tick_intervals is 0.
/// Total: past the years a calendar date holds (+-32767) there are none.
///
/// The cost grows with the ticks and with the transitions in the window,
/// which in a real zone are days apart. Packed around one midnight they cost
/// their number squared: at most max_zone_transitions^2 / 4 steps.
[[nodiscard]] TimeTicks time_ticks(core::TimeRange window, TickSpace space,
                                   const ZoneOffsets& zone);

/// Made only by time_ticks.
class TimeTicks {
 public:
  /// The step the ticks are on; nullopt exactly when there are none.
  [[nodiscard]] std::optional<TimeStep> step() const noexcept { return step_; }
  [[nodiscard]] std::span<const TimeTick> ticks() const noexcept {
    return ticks_;
  }

  friend bool operator==(const TimeTicks&, const TimeTicks&) = default;

 private:
  TimeTicks() = default;
  TimeTicks(TimeStep step, std::vector<TimeTick> ticks) noexcept
      : step_{step}, ticks_{std::move(ticks)} {}

  friend TimeTicks time_ticks(core::TimeRange window, TickSpace space,
                              const ZoneOffsets& zone);

  std::optional<TimeStep> step_;
  std::vector<TimeTick> ticks_;
};

}  // namespace mov::view
