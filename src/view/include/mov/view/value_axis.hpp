// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>

#include "mov/core/series_ops.hpp"
#include "mov/view/tick_space.hpp"

/// A pane's value axis (docs/chart-design.md section 5.6): the range it
/// shows, made by autoscale from what is visible, and the ticks on it. The
/// value labels, the grid and the painter all draw the same ValueTicks.
///
/// Every function here is total. The arithmetic is not constexpr: floor,
/// ceil and nextafter are not constant expressions in MSVC's STL or
/// libc++ (P0533), so the tests are runtime tests.
namespace mov::view {

class PlotRange;

/// The value range a pane shows for what is visible in its window: the
/// join of its shown series' visible ranges (view::visible_range), padded
/// by 5 % of its width on each side and kept finite (data at +-1e308 is
/// padded only up to the largest double). A flat or near-flat range (one
/// too narrow to be a PlotRange) is centred in plus or minus one power of
/// ten at its order of magnitude: 1.23 shows from 0.23 to 2.23, 0 from -1
/// to 1, 5e15 from 4e15 to 6e15. nullopt when nothing is visible and for a
/// range that is not finite or has min > max; the surface keeps the last
/// range then (`value_or(previous)`), and PlotRange::initial before any.
/// Stateless.
[[nodiscard]] std::optional<PlotRange> autoscale(
    std::optional<core::ValueRange> visible) noexcept;

/// A finite value range with min < max, wide enough to hold distinct
/// ticks: max - min is more than 64 ulps of max(|min|, |max|), so ticks
/// computed as integer multiples of a step are distinct (value_ticks).
/// Only autoscale and initial make one; max - min may exceed the largest
/// double (from the lowest double to the largest).
class PlotRange {
 public:
  /// [0, 1]: the range of a pane that has never shown a value.
  [[nodiscard]] static constexpr PlotRange initial() noexcept {
    return PlotRange{0.0, 1.0};
  }

  [[nodiscard]] constexpr double min() const noexcept { return min_; }
  [[nodiscard]] constexpr double max() const noexcept { return max_; }

  /// min <= value <= max: where a difference pane draws its zero line.
  [[nodiscard]] constexpr bool contains(double value) const noexcept {
    return min_ <= value and value <= max_;
  }

  /// Where `value` lies on the axis: 0 at min, 1 at max, outside [0, 1]
  /// beyond them; a NaN value gives NaN. Never overflows, from the lowest
  /// double to the largest.
  [[nodiscard]] double fraction_of(double value) const noexcept;

  friend constexpr bool operator==(PlotRange, PlotRange) = default;

 private:
  constexpr PlotRange(double min, double max) noexcept : min_{min}, max_{max} {}

  friend std::optional<PlotRange> autoscale(
      std::optional<core::ValueRange> visible) noexcept;

  double min_;
  double max_;
};

/// The most decimals a tick label gets: a step of 1e-300 is labelled with
/// 10, not 300.
inline constexpr int max_tick_decimals = 10;

/// The most decimals a readout value gets (value_decimals).
inline constexpr int max_value_decimals = 6;

class ValueTicks;

/// The ticks of a pane's value axis. The step is the smallest of 1, 2, 2.5
/// and 5 times a power of ten for which
/// `(ceil(max / step) - floor(min / step)) * min_spacing <= extent`, and is
/// at least 4 ulps of max(|min|, |max|), so no two ticks coincide (a range
/// of 1 at 5e15 gets a step of 5, not 0.2). When no step meets the rule (a
/// pane too short for two labels), the step is the first one wider than
/// the range's magnitude, which gives at most one tick (at most three at
/// +-1e308). So the ticks number at most
/// max(tick_intervals(space) + 1, 3), whatever the input. Total.
[[nodiscard]] ValueTicks value_ticks(PlotRange range, TickSpace space) noexcept;

/// Ticks at `(first + i) * step` for i in [0, count): every multiple of the
/// step inside the range, in increasing order. Made only by value_ticks.
class ValueTicks {
 public:
  /// The distance between two ticks: positive and finite.
  [[nodiscard]] constexpr double step() const noexcept { return step_; }
  /// The first tick's multiple of the step. |first| + count < 2^51, so
  /// every multiple is exact as a double.
  [[nodiscard]] constexpr std::int64_t first() const noexcept { return first_; }
  /// The number of ticks; 0 when no multiple of the step is in the range.
  [[nodiscard]] constexpr std::size_t count() const noexcept { return count_; }
  /// The decimals a label needs for this step: max(0, -exponent), plus one
  /// for 2.5 times a power of ten, at most max_tick_decimals.
  [[nodiscard]] constexpr int decimals() const noexcept { return decimals_; }

  /// The tick values, increasing, each computed from its index (never by
  /// adding steps), so a tick loop cannot stall on a step below an ulp.
  [[nodiscard]] auto values() const noexcept {
    return std::views::iota(std::size_t{0}, count_) |
           std::views::transform([step = step_,
                                  first = first_](std::size_t i) noexcept {
             return static_cast<double>(first + static_cast<std::int64_t>(i)) *
                    step;
           });
  }

  friend constexpr bool operator==(const ValueTicks&,
                                   const ValueTicks&) = default;

 private:
  struct Fields {
    double step;
    std::int64_t first;
    std::size_t count;
    int decimals;
  };

  explicit constexpr ValueTicks(Fields f) noexcept
      : step_{f.step},
        first_{f.first},
        count_{f.count},
        decimals_{f.decimals} {}

  friend ValueTicks value_ticks(PlotRange range, TickSpace space) noexcept;

  double step_;
  std::int64_t first_;
  std::size_t count_;
  int decimals_;
};

/// The decimals of a readout value on a pane with these ticks: the ticks'
/// decimals plus one, at most max_value_decimals.
[[nodiscard]] constexpr int value_decimals(const ValueTicks& ticks) noexcept {
  return ticks.decimals() < max_value_decimals ? ticks.decimals() + 1
                                               : max_value_decimals;
}

}  // namespace mov::view
