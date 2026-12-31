// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/units.hpp"
#include "mov/view/value_axis.hpp"

/// The scatter plot of a layer of high-water marks: modeled over observed, on
/// one scale for both axes, so that a mark that the model meets lies on the
/// diagonal. Everything here is a value in the plot's own square, whoever draws
/// it and however large.
///
/// Dry marks have no place in it, and are in no statistic but the count.
namespace mov::view {

/// What the user chose for a layer's plot.
struct HwmPlotSettings {
  core::Intercept intercept = core::Intercept::through_origin;
  /// How wide the band around the mean error is; nullopt for no band.
  std::optional<core::MarkBand> band = core::MarkBand::two;
  friend constexpr bool operator==(const HwmPlotSettings&,
                                   const HwmPlotSettings&) = default;
};

/// What the plot needs of all marks together: with it, other settings or units
/// cost nothing.
struct HwmTotals {
  struct Heights {
    core::Length lowest;
    core::Length highest;
    friend constexpr bool operator==(const Heights&, const Heights&) = default;
  };
  core::Moments moments;
  /// Of the observed and the modeled heights of the wet marks; nullopt without
  /// one.
  std::optional<Heights> heights;
  friend constexpr bool operator==(const HwmTotals&,
                                   const HwmTotals&) = default;
};
/// The heights of two sets of marks together; nullopt is a set without a wet
/// one. Exact, so that any grouping gives the same.
[[nodiscard]] std::optional<HwmTotals::Heights> join(
    const std::optional<HwmTotals::Heights>& a,
    const std::optional<HwmTotals::Heights>& b) noexcept;
/// Linear in the marks.
[[nodiscard]] HwmTotals hwm_totals(std::span<const core::HighWaterMark> marks);

/// A place in the plot, as shares of its side: (0, 0) is the lower left corner,
/// (1, 1) the upper right one.
struct PlotPlace {
  double across;
  double up;
  friend constexpr bool operator==(const PlotPlace&,
                                   const PlotPlace&) = default;
};
struct PlotSegment {
  PlotPlace from;
  PlotPlace to;
  friend constexpr bool operator==(const PlotSegment&,
                                   const PlotSegment&) = default;
};

/// Both axes: observed across, modeled up.
struct HwmAxes {
  /// The same at every size of the plot, with a tick at each end.
  PlotRange range;
  ValueTicks ticks;
  core::LengthUnit unit;

  [[nodiscard]] PlotPlace place(core::Length observed,
                                core::Length modeled) const noexcept {
    return {.across = range.fraction_of(observed.as(unit)),
            .up = range.fraction_of(modeled.as(unit))};
  }
  /// nullopt for a dry mark.
  [[nodiscard]] std::optional<PlotPlace> place(
      const core::HighWaterMark& mark) const noexcept;

  friend constexpr bool operator==(const HwmAxes&, const HwmAxes&) = default;
};

/// The band around the mean error, as much of it as lies in the plot.
struct HwmBand {
  /// Its corners, in the order of a convex outline.
  std::vector<PlotPlace> outline;
  /// Its two limits; nullopt for one that lies outside the plot.
  std::optional<PlotSegment> upper;
  std::optional<PlotSegment> lower;
};

/// The plot without its discs.
struct HwmPlot {
  std::expected<core::HwmStats, core::HwmStatsError> stats;
  /// nullopt without a wet mark: there is nothing to plot. They hold every wet
  /// mark, and the zero too unless the marks are far from it.
  std::optional<HwmAxes> axes;
  /// Where model and mark agree: corner to corner, as both axes are one.
  static constexpr PlotSegment agreement{.from = {.across = 0.0, .up = 0.0},
                                         .to = {.across = 1.0, .up = 1.0}};
  /// What of the regression lies in the plot; nullopt without a regression, or
  /// where it meets a corner alone.
  std::optional<PlotSegment> regression;
  /// nullopt where none is asked for, without a standard deviation or with one
  /// of nothing, as equal errors have, and where the band misses the plot: so
  /// its limits are never drawn without it.
  std::optional<HwmBand> band;
};
[[nodiscard]] HwmPlot hwm_plot(const HwmTotals& totals,
                               const HwmPlotSettings& settings,
                               core::LengthUnit unit);

/// The centers of a plot's discs by class (core::class_index).
using HwmDiscs =
    std::array<std::vector<PlotPlace>, core::every_error_class.size()>;
/// The order to draw the classes in, whoever draws the plot: the middle ones
/// first, then outwards. A large error is what one looks for, and many small
/// ones must not cover it.
inline constexpr auto hwm_drawing_order = [] {
  auto order = core::every_error_class;
  std::ranges::sort(order, std::ranges::less{}, [](core::HwmCategory category) {
    // Twice the distance from the middle, which lies between two classes.
    const auto place = static_cast<int>(*core::class_index(category));
    const int off =
        (2 * place) - static_cast<int>(core::every_error_class.size()) + 1;
    return std::pair{off < 0 ? -off : off, place};
  });
  return order;
}();
/// The discs of the wet marks on a plot of `side_px` pixels. Of those of one
/// class whose centers fall on one pixel there is one, the first of the file:
/// 10,000 marks lie on few pixels, and another disc there would not be seen.
/// `categories` are the marks' own (HwmPayload::categories). n log n in the
/// marks.
[[nodiscard]] HwmDiscs hwm_discs(std::span<const core::HighWaterMark> marks,
                                 std::span<const core::HwmCategory> categories,
                                 const HwmAxes& axes, double side_px);

/// The wet mark nearest to `at`, the first of the file where several are;
/// nullopt where none is within `reach`, a share of the plot's side. Linear.
[[nodiscard]] std::optional<std::uint32_t> nearest_mark(
    std::span<const core::HighWaterMark> marks, const HwmAxes& axes,
    PlotPlace at, double reach);

/// Where a key leads from a mark in the plot.
enum class PlotStep : std::uint8_t {
  /// The next lower or higher observed height.
  left,
  right,
  /// The next lower or higher modeled height.
  down,
  up,
  /// The lowest and the highest observed height.
  first,
  last,
};
/// The wet mark that `step` leads to from mark `from`. Equal heights go by the
/// other height, then by the place in the file, so that `right` alone passes
/// every mark once. `from` itself at the end of the way. Without `from`, or
/// from a dry mark: the lowest for a step up or right, the highest for one down
/// or left. nullopt without a wet mark. Linear.
[[nodiscard]] std::optional<std::uint32_t> stepped_mark(
    std::span<const core::HighWaterMark> marks,
    std::optional<std::uint32_t> from, PlotStep step);

}  // namespace mov::view
