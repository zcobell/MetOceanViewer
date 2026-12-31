// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <variant>

#include "mov/core/series_ops.hpp"
#include "mov/view/tick_space.hpp"

/// A pane's value axis (docs/chart-design.md section 5.6): the range it
/// shows, made by autoscale from what is visible, and the ticks on it with
/// the notation of their labels. The value labels, the grid and the
/// painter all draw the same ValueTicks.
///
/// Every function here is total. The arithmetic is not constexpr: floor,
/// ceil and nextafter are not constant expressions in MSVC's STL or
/// libc++ (P0533), so the tests are runtime tests.
namespace mov::view {

class PlotRange;
struct WholeSteps;

/// (value - low) / (high - low) for finite low < high: where a value lies on an
/// axis. No difference overflows for a finite value (one that would is taken
/// halved), so the result is infinite only where the fraction itself passes the
/// largest double. NaN gives NaN. The value ticks, the crosshair's dots and the
/// chart's lines all go by it.
[[nodiscard]] double fraction_between(double value, double low,
                                      double high) noexcept;

/// The value range a pane shows for what is visible in its window: the
/// join of its shown series' visible ranges (view::visible_range), padded
/// by 5 % of its width on each side and kept finite (data at +-1e308 is
/// padded only up to the largest double). A flat or near-flat range (one
/// too narrow to be a PlotRange) is centered in plus or minus one power of
/// ten at its order of magnitude: 1.23 shows from 0.23 to 2.23, 0 from -1
/// to 1, 5e15 from 4e15 to 6e15. nullopt when nothing is visible and for a
/// range that is not finite or has min > max; the surface keeps the last
/// range then (`value_or(previous)`), and PlotRange::initial before any.
/// Stateless.
[[nodiscard]] std::optional<PlotRange> autoscale(
    std::optional<core::ValueRange> visible) noexcept;

/// `range` with its maximum raised so that the top `fraction` of the pane is
/// free of what the range was made from (K23: room for the zoom pill or the
/// "Now" label): max' = min + (max - min) / (1 - fraction). The fraction is
/// the free pixels over the pane's height, clamped to [0, 0.5]; one that is
/// not finite (a pane not laid out yet) changes nothing. The maximum stops at
/// the largest double.
[[nodiscard]] PlotRange with_headroom(PlotRange range,
                                      double fraction) noexcept;

/// A finite value range with min < max and max - min more than 64 ulps of
/// max(|min|, |max|), so it holds many multiples of any step of at least 4
/// ulps (value_ticks' floor, which is what keeps ticks distinct). Only
/// autoscale, on_whole_steps, with_headroom and initial make one; max - min may
/// exceed the largest double (from the lowest double to the largest).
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

  /// Where `value` lies on the axis: exactly 0 at min and 1 at max, in
  /// [0, 1] between them, outside it beyond them (fraction_between).
  [[nodiscard]] double fraction_of(double value) const noexcept;

  friend constexpr bool operator==(PlotRange, PlotRange) = default;

 private:
  constexpr PlotRange(double min, double max) noexcept : min_{min}, max_{max} {}

  /// autoscale's body over a visible range.
  [[nodiscard]] static std::optional<PlotRange> holding(
      core::ValueRange visible) noexcept;

  friend std::optional<PlotRange> autoscale(
      std::optional<core::ValueRange> visible) noexcept;
  friend std::optional<WholeSteps> on_whole_steps(
      std::optional<core::ValueRange> visible, std::size_t intervals) noexcept;
  friend PlotRange with_headroom(PlotRange range, double fraction) noexcept;

  double min_;
  double max_;
};

/// Tick labels in fixed notation with this many decimals: 0.25 with 2.
struct FixedNotation {
  int decimals;
  friend constexpr bool operator==(FixedNotation, FixedNotation) = default;
};

/// Tick labels in scientific notation, each with its own exponent and
/// `significant` significant digits: 1.25e-13 with 3. `exponent` is the
/// decimal exponent of the largest |tick|, whose label is the widest.
struct ScientificNotation {
  int exponent;
  int significant;
  friend constexpr bool operator==(ScientificNotation,
                                   ScientificNotation) = default;
};

/// How a pane's value labels are written, so that no two adjacent tick
/// labels read the same.
using LabelNotation = std::variant<FixedNotation, ScientificNotation>;

/// The most decimals a fixed tick label gets. A step that needs more (below
/// 1e-10) is labeled in scientific notation.
inline constexpr int max_tick_decimals = 10;

/// From this |tick| up, labels are scientific: fixed ones would run past 15
/// digits, and past 2^53 their low digits are the rounding of a computed
/// step (1e308 printed fixed is 309 digits of it).
inline constexpr double scientific_magnitude = 1e15;

/// The most significant digits a label gets: std::numeric_limits<double>::
/// max_digits10, which tells any two doubles apart.
inline constexpr int max_significant_digits = 17;

/// The most decimals a fixed readout value gets (value_notation): as many
/// as a tick label can have.
inline constexpr int max_value_decimals = max_tick_decimals;

/// The reference wording of `value` in `notation`: std::format's "{:.Nf}"
/// or "{:.Ne}", so the "C" locale. value_ticks, the tests and the fuzzer
/// check labels with it; ui's localized NumberLabel writes the same digits.
[[nodiscard]] std::string reference_label(double value, LabelNotation notation);

class ValueTicks;

/// The ticks of a pane's value axis.
///
/// The step is the smallest of 1, 2, 2.5 and 5 times a power of ten that is
/// min_spacing long on screen, `step / (max - min) * extent >= min_spacing`,
/// and at least 4 ulps of max(|min|, |max|), so no two ticks coincide
/// ([5e15, 5e15 + 100] gets a step of 5, not 0.2). So adjacent ticks are at
/// least min_spacing apart, less the rounding of each tick to a double (two
/// ulps of the magnitude).
///
/// Where no step up to the range's magnitude is that long, or the pane has no
/// room for a label (tick_intervals 0), the step is the first one past the
/// magnitude: at most one tick (at most three at +-1e308). When the rule's
/// step has no multiple in the range but the pane has room for one label, the
/// step is the widest candidate with a multiple in it, which gives one tick:
/// [1.104, 1.896] on 22 px, 20 px a label, is labeled 1.5.
///
/// The ticks number at most max(tick_intervals(space) + 1, 3), whatever
/// the input. The notation is the step's: fixed with its decimals, or
/// scientific below 1e-10 or from scientific_magnitude up; with one digit
/// more, or 17 significant digits, where two adjacent labels would still
/// read the same (reference_label). Total.
[[nodiscard]] ValueTicks value_ticks(PlotRange range, TickSpace space) noexcept;

/// Ticks at `m * step` for m in [first, first + count): every multiple of
/// the step inside the range, in increasing order. Made only by
/// value_ticks.
class ValueTicks {
 public:
  /// The distance between two ticks: positive and finite.
  [[nodiscard]] constexpr double step() const noexcept { return step_; }
  /// The first tick's multiple of the step. |first| + count < 2^51, so
  /// every multiple is exact as a double.
  [[nodiscard]] constexpr std::int64_t first() const noexcept { return first_; }
  /// The number of ticks; 0 when no multiple of the step is in the range.
  [[nodiscard]] constexpr std::size_t count() const noexcept { return count_; }
  /// How the labels are written: no two adjacent ones read the same.
  [[nodiscard]] constexpr LabelNotation notation() const noexcept {
    return notation_;
  }

  /// The tick values, increasing, each computed from its multiple (never
  /// by adding steps), so a tick loop cannot stall on a step below an ulp.
  [[nodiscard]] auto values() const noexcept {
    return std::views::iota(first_,
                            first_ + static_cast<std::int64_t>(count_)) |
           std::views::transform([step = step_](std::int64_t m) noexcept {
             return static_cast<double>(m) * step;
           });
  }

  friend constexpr bool operator==(const ValueTicks&,
                                   const ValueTicks&) = default;

 private:
  struct Fields {
    double step;
    std::int64_t first;
    std::size_t count;
    LabelNotation notation;
  };

  explicit constexpr ValueTicks(Fields f) noexcept
      : step_{f.step},
        first_{f.first},
        count_{f.count},
        notation_{f.notation} {}

  friend ValueTicks value_ticks(PlotRange range, TickSpace space) noexcept;
  friend std::optional<WholeSteps> on_whole_steps(
      std::optional<core::ValueRange> visible, std::size_t intervals) noexcept;

  double step_;
  std::int64_t first_;
  std::size_t count_;
  LabelNotation notation_;
};

/// An axis that begins and ends on a tick, as a plot with a frame round it has.
struct WholeSteps {
  PlotRange range;
  ValueTicks ticks;
  friend constexpr bool operator==(const WholeSteps&,
                                   const WholeSteps&) = default;
};
/// `visible` widened outwards to multiples of value_ticks' step for about
/// `intervals` of them. autoscale's range, with value_ticks' ticks, where there
/// is no such multiple to widen to: `visible` is one multiple alone, or ends at
/// the largest double. nullopt where autoscale has none.
[[nodiscard]] std::optional<WholeSteps> on_whole_steps(
    std::optional<core::ValueRange> visible, std::size_t intervals) noexcept;

/// `own` with at least the digits of `other`: the larger of two counts of
/// decimals, or of significant digits. A readout folds it over its panes of
/// one unit, so that their values line up (section 5.7). Two notations of
/// different kinds do not line up at any count, and `own` stays as it is, so
/// a value never shows fewer digits than its axis.
[[nodiscard]] constexpr LabelNotation refined(LabelNotation own,
                                              LabelNotation other) noexcept {
  auto* const fixed = std::get_if<FixedNotation>(&own);
  const auto* const other_fixed = std::get_if<FixedNotation>(&other);
  if (fixed != nullptr and other_fixed != nullptr) {
    fixed->decimals = std::max(fixed->decimals, other_fixed->decimals);
  }
  auto* const scientific = std::get_if<ScientificNotation>(&own);
  const auto* const other_scientific = std::get_if<ScientificNotation>(&other);
  if (scientific != nullptr and other_scientific != nullptr) {
    scientific->significant =
        std::max(scientific->significant, other_scientific->significant);
  }
  return own;
}

/// The notation of a readout value on a pane with these ticks: the ticks'
/// with one digit more, at most max_value_decimals fixed decimals or
/// max_significant_digits significant digits. Never fewer digits than the
/// tick labels.
// std::visit throws only on a valueless variant.
// NOLINTNEXTLINE(bugprone-exception-escape)
[[nodiscard]] constexpr LabelNotation value_notation(
    const ValueTicks& ticks) noexcept {
  struct OneMore {
    constexpr LabelNotation operator()(FixedNotation f) const noexcept {
      return FixedNotation{.decimals =
                               std::min(f.decimals + 1, max_value_decimals)};
    }
    constexpr LabelNotation operator()(ScientificNotation s) const noexcept {
      return ScientificNotation{
          .exponent = s.exponent,
          .significant = std::min(s.significant + 1, max_significant_digits)};
    }
  };
  return std::visit(OneMore{}, ticks.notation());
}

}  // namespace mov::view
