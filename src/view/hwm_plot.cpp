// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/hwm_plot.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/units.hpp"
#include "mov/view/value_axis.hpp"

namespace mov::view {

namespace {

/// The modeled height; nullopt for a dry mark.
[[nodiscard]] std::optional<core::Length> modeled_height(
    const core::HighWaterMark& mark) noexcept {
  const auto* const wet = std::get_if<core::Wet>(&mark.modeled);
  return wet != nullptr ? std::optional{wet->elevation} : std::nullopt;
}

/// `heights` with 0 too, where that takes no more than half of the axis:
/// heights begin there, and a line through zero starts there. Marks far above
/// it, as inland ones are, would be pushed into a corner.
[[nodiscard]] core::ValueRange with_near_zero(core::ValueRange heights) {
  const double width = heights.max - heights.min;
  if (heights.min > 0.0 and heights.min <= width) {
    return {.min = 0.0, .max = heights.max};
  }
  if (heights.max < 0.0 and -heights.max <= width) {
    return {.min = heights.min, .max = 0.0};
  }
  return heights;
}

[[nodiscard]] std::optional<HwmAxes> axes_of(
    const std::optional<HwmTotals::Heights>& heights, core::LengthUnit unit) {
  // About as many as the plot in the Details card has room to label.
  constexpr std::size_t intervals = 6;
  // A mark with the lowest height of all and the highest is in a corner where
  // both are on a step, and the regression through it has left the plot: such
  // axes get a step more. Not where an end is zero: the line through a mark in
  // such a corner is an axis.
  const auto off_the_corners = [](core::ValueRange all) {
    const double room = (all.max - all.min) / 100.0;
    return core::ValueRange{.min = all.min - room, .max = all.max + room};
  };
  return heights
      .and_then([&](const HwmTotals::Heights& h) {
        const core::ValueRange all{.min = h.lowest.as(unit),
                                   .max = h.highest.as(unit)};
        const auto steps = on_whole_steps(with_near_zero(all), intervals);
        const bool has_corner = steps and steps->range.min() == all.min and
                                steps->range.max() == all.max and
                                all.min != 0.0 and all.max != 0.0;
        // No such step past the largest double.
        return has_corner ? on_whole_steps(off_the_corners(all), intervals)
                                .or_else([&steps] { return steps; })
                          : steps;
      })
      .transform([unit](const WholeSteps& axis) {
        return HwmAxes{.range = axis.range, .ticks = axis.ticks, .unit = unit};
      });
}

/// What of the line up = at_left + slope across lies in the plot; nullopt where
/// none of it does, or a corner alone.
[[nodiscard]] std::optional<PlotSegment> in_plot(double slope,
                                                 double at_left) noexcept {
  double enters = 0.0;
  double leaves = 1.0;
  if (slope != 0.0) {
    const double at_floor = -at_left / slope;
    const double at_top = (1.0 - at_left) / slope;
    enters = std::max(enters, std::min(at_floor, at_top));
    leaves = std::min(leaves, std::max(at_floor, at_top));
  } else if (at_left < 0.0 or at_left > 1.0) {
    return std::nullopt;
  }
  if (not(enters < leaves)) {
    return std::nullopt;
  }
  const auto on_line = [=](double across) {
    return PlotPlace{.across = across,
                     .up = std::clamp(at_left + (slope * across), 0.0, 1.0)};
  };
  return PlotSegment{.from = on_line(enters), .to = on_line(leaves)};
}

/// The part of the convex `outline` where `inside`, linear in the place, is not
/// negative.
template <class Inside>
[[nodiscard]] std::vector<PlotPlace> cut(const std::vector<PlotPlace>& outline,
                                         const Inside& inside) {
  std::vector<PlotPlace> next = outline;
  if (not next.empty()) {
    std::ranges::rotate(next, next.begin() + 1);
  }
  std::vector<PlotPlace> kept;
  // One or two corners for each side.
  for (const auto& [a, b] : std::views::zip(outline, next)) {
    const double at_a = inside(a);
    const double at_b = inside(b);
    if (at_a >= 0.0) {
      kept.push_back(a);
    }
    if ((at_a > 0.0 and at_b < 0.0) or (at_a < 0.0 and at_b > 0.0)) {
      const double t = at_a / (at_a - at_b);
      kept.push_back({.across = std::lerp(a.across, b.across, t),
                      .up = std::lerp(a.up, b.up, t)});
    }
  }
  return kept;
}

/// The band between two lines of slope 1 that meet the left side at `low` and
/// `high`.
[[nodiscard]] std::vector<PlotPlace> band_between(double low, double high) {
  if (not(low < high)) {
    return {};
  }
  const std::vector<PlotPlace> plot{{.across = 0.0, .up = 0.0},
                                    {.across = 1.0, .up = 0.0},
                                    {.across = 1.0, .up = 1.0},
                                    {.across = 0.0, .up = 1.0}};
  const std::vector<PlotPlace> band =
      cut(cut(plot, [low](PlotPlace p) { return p.up - p.across - low; }),
          [high](PlotPlace p) { return high - (p.up - p.across); });
  // A corner of the plot, or a line, is no area.
  return band.size() > 2 ? band : std::vector<PlotPlace>{};
}

[[nodiscard]] std::optional<PlotSegment> regression_in(
    const HwmAxes& axes, const core::LinearFit& fit) {
  const auto [slope, intercept] = std::visit(
      core::Overloaded{
          [](const core::ThroughOrigin& f) { return std::pair{f.slope, 0.0}; },
          [&axes](const core::Free& f) {
            return std::pair{f.slope, f.intercept.as(axes.unit)};
          }},
      fit);
  // One scale for both axes, so that the slope is the same in the square.
  return in_plot(
      slope, axes.range.fraction_of(intercept + (slope * axes.range.min())));
}

/// A share of the plot's side for a difference of heights.
[[nodiscard]] double share_of(const HwmAxes& axes, core::Length difference) {
  return difference.as(axes.unit) / (axes.range.max() - axes.range.min());
}

/// What a step is, taken apart.
struct Way {
  /// By the observed height, not the modeled one.
  bool sideways;
  bool forward;
  /// To the last mark there is, from wherever.
  bool to_an_end;
  /// Of the marks on the way it takes the least, not the greatest.
  bool least;
};
[[nodiscard]] constexpr Way way_of(PlotStep step) noexcept {
  const bool forward = step == PlotStep::right or step == PlotStep::up;
  return {.sideways = step != PlotStep::down and step != PlotStep::up,
          .forward = forward,
          .to_an_end = step == PlotStep::first or step == PlotStep::last,
          .least = forward or step == PlotStep::first};
}

/// A mark's heights in the order a step goes by, then its place in the file.
using StepKey = std::tuple<double, double, std::uint32_t>;

[[nodiscard]] std::optional<StepKey> step_key(
    std::span<const core::HighWaterMark> marks, std::uint32_t i,
    bool sideways) {
  return modeled_height(marks[i]).transform([&](core::Length modeled) {
    const double across = marks[i].observed.as(core::LengthUnit::meter);
    const double up = modeled.as(core::LengthUnit::meter);
    return sideways ? StepKey{across, up, i} : StepKey{up, across, i};
  });
}

}  // namespace

HwmTotals hwm_totals(std::span<const core::HighWaterMark> marks) {
  const auto joined = [](const std::optional<HwmTotals::Heights>& all,
                         const core::HighWaterMark& mark) {
    const std::optional<core::Length> modeled = modeled_height(mark);
    if (not modeled) {
      return all;
    }
    const auto [low, high] = std::minmax({mark.observed, *modeled});
    return std::optional{HwmTotals::Heights{
        .lowest = all ? std::min(all->lowest, low) : low,
        .highest = all ? std::max(all->highest, high) : high}};
  };
  return {.moments = core::wet_moments(marks),
          .heights = std::ranges::fold_left(
              marks, std::optional<HwmTotals::Heights>{}, joined)};
}

std::optional<PlotPlace> HwmAxes::place(
    const core::HighWaterMark& mark) const noexcept {
  return modeled_height(mark).transform(
      [&](core::Length modeled) { return place(mark.observed, modeled); });
}

HwmPlot hwm_plot(const HwmTotals& totals, const HwmPlotSettings& settings,
                 core::LengthUnit unit) {
  HwmPlot plot{.stats = core::hwm_stats(totals.moments, settings.intercept),
               .axes = axes_of(totals.heights, unit),
               .regression = std::nullopt,
               .band = {},
               .band_limits = {}};
  if (not plot.stats or not plot.axes) {
    return plot;
  }
  const HwmAxes& axes = *plot.axes;
  plot.regression = regression_in(axes, plot.stats->fit);
  if (settings.band and plot.stats->error_stddev) {
    const double middle = share_of(axes, plot.stats->mean_error);
    const double half =
        static_cast<double>(std::to_underlying(*settings.band)) *
        share_of(axes, *plot.stats->error_stddev);
    plot.band = band_between(middle - half, middle + half);
    plot.band_limits = {in_plot(1.0, middle + half),
                        in_plot(1.0, middle - half)};
  }
  return plot;
}

HwmDiscs hwm_discs(std::span<const core::HighWaterMark> marks,
                   std::span<const core::HwmCategory> categories,
                   const HwmAxes& axes, double side_px) {
  assert(marks.size() == categories.size());
  struct Disc {
    std::size_t class_index;
    std::int64_t column;
    std::int64_t row;
    std::size_t mark;
    PlotPlace at;

    [[nodiscard]] auto pixel() const {
      return std::tuple{class_index, column, row};
    }
  };
  // The axes hold every wet mark, so each share is in [0, 1].
  const auto pixel_of = [side = std::clamp(side_px, 1.0, 1e6)](double share) {
    return static_cast<std::int64_t>(share * side);
  };
  std::vector<Disc> discs;
  discs.reserve(marks.size());
  // The marks' own numbers are needed, so that the first of the file is kept.
  for (std::size_t i = 0; i < marks.size(); ++i) {
    const auto index = core::class_index(categories[i]);
    const auto at = axes.place(marks[i]);
    if (index and at) {
      discs.push_back({.class_index = *index,
                       .column = pixel_of(at->across),
                       .row = pixel_of(at->up),
                       .mark = i,
                       .at = *at});
    }
  }
  std::ranges::sort(discs, std::ranges::less{}, [](const Disc& d) {
    return std::tuple_cat(d.pixel(), std::tuple{d.mark});
  });
  const auto repeated =
      std::ranges::unique(discs, std::ranges::equal_to{}, &Disc::pixel);
  HwmDiscs out;
  std::ranges::for_each(discs.begin(), repeated.begin(), [&out](const Disc& d) {
    out.at(d.class_index).push_back(d.at);
  });
  return out;
}

std::optional<std::uint32_t> nearest_mark(
    std::span<const core::HighWaterMark> marks, const HwmAxes& axes,
    PlotPlace at, double reach) {
  struct Nearest {
    std::optional<std::uint32_t> mark;
    double distance;
  };
  const auto nearer = [&](Nearest best, std::uint32_t i) {
    const std::optional<PlotPlace> place = axes.place(marks[i]);
    if (not place) {
      return best;
    }
    const double distance =
        std::hypot(place->across - at.across, place->up - at.up);
    const bool closer =
        best.mark ? distance < best.distance : distance <= best.distance;
    return closer ? Nearest{.mark = i, .distance = distance} : best;
  };
  return std::ranges::fold_left(
             std::views::iota(std::uint32_t{0},
                              static_cast<std::uint32_t>(marks.size())),
             Nearest{.mark = std::nullopt, .distance = reach}, nearer)
      .mark;
}

std::optional<std::uint32_t> stepped_mark(
    std::span<const core::HighWaterMark> marks,
    std::optional<std::uint32_t> from, PlotStep step) {
  const Way way = way_of(step);
  const std::optional<StepKey> here =
      from and *from < marks.size() and not way.to_an_end
          ? step_key(marks, *from, way.sideways)
          : std::nullopt;
  // Without a mark to go from, all of them lie on the way.
  constexpr double beyond = std::numeric_limits<double>::infinity();
  const StepKey start = here.value_or(way.forward ? StepKey{-beyond, -beyond, 0}
                                                  : StepKey{beyond, beyond, 0});
  const auto better = [&](std::optional<StepKey> best, std::uint32_t i) {
    const std::optional<StepKey> key = step_key(marks, i, way.sideways);
    if (not key or not(way.forward ? *key > start : *key < start)) {
      return best;
    }
    return not best or (way.least ? *key < *best : *key > *best) ? key : best;
  };
  const std::optional<StepKey> found = std::ranges::fold_left(
      std::views::iota(std::uint32_t{0},
                       static_cast<std::uint32_t>(marks.size())),
      std::optional<StepKey>{}, better);
  if (found) {
    return std::get<std::uint32_t>(*found);
  }
  // At the end already.
  return here ? from : std::nullopt;
}

}  // namespace mov::view
