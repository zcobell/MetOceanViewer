// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/hwm_plot.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/filter_map.hpp"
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
  constexpr std::size_t intervals = 7;
  // A mark with the lowest height of all and the highest is in a corner where
  // both are on a step, or next to one, and the regression through it has left
  // the plot: such axes get a step more. Not where an end is zero: the line
  // through a mark in such a corner is an axis.
  const auto has_corner = [](const PlotRange& axis, core::ValueRange all) {
    // Less than a pixel of the largest plot, and more than what the rounding of
    // a decimal, or of a foot, is off.
    const double near = (axis.max() - axis.min()) / 1e4;
    return all.min - axis.min() < near and axis.max() - all.max < near and
           axis.min() != 0.0 and axis.max() != 0.0;
  };
  const auto off_the_corners = [](core::ValueRange all) {
    const double room = (all.max - all.min) / 100.0;
    return core::ValueRange{.min = all.min - room, .max = all.max + room};
  };
  return heights
      .and_then([&](const HwmTotals::Heights& h) {
        const core::ValueRange all{.min = h.lowest.as(unit),
                                   .max = h.highest.as(unit)};
        const auto steps = on_whole_steps(with_near_zero(all), intervals);
        // No such step past the largest double.
        return steps and has_corner(steps->range, all)
                   ? on_whole_steps(off_the_corners(all), intervals)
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
/// negative: a step of Sutherland and Hodgman's clipping, by one half-plane.
template <class Inside>
[[nodiscard]] std::vector<PlotPlace> cut(const std::vector<PlotPlace>& outline,
                                         const Inside& inside) {
  std::vector<PlotPlace> kept;
  if (outline.empty()) {
    return kept;
  }
  // Each side, from the corner before, gives no corner, one or two.
  PlotPlace a = outline.back();
  for (const PlotPlace& b : outline) {
    const double at_a = inside(a);
    const double at_b = inside(b);
    if ((at_a > 0.0 and at_b < 0.0) or (at_a < 0.0 and at_b > 0.0)) {
      const double t = at_a / (at_a - at_b);
      kept.push_back({.across = std::lerp(a.across, b.across, t),
                      .up = std::lerp(a.up, b.up, t)});
    }
    if (at_b >= 0.0) {
      kept.push_back(b);
    }
    a = b;
  }
  return kept;
}

/// The band `half` to either side of `middle`, of slope 1: both are shares of
/// the plot's side, up from the diagonal.
[[nodiscard]] std::optional<HwmBand> band_around(double middle, double half) {
  // Equal errors have a deviation of nothing, or of what their rounding is off:
  // a billionth of the plot is no band.
  if (not(half > 1e-9)) {
    return std::nullopt;
  }
  const double low = middle - half;
  const double high = middle + half;
  const std::vector<PlotPlace> plot{{.across = 0.0, .up = 0.0},
                                    {.across = 1.0, .up = 0.0},
                                    {.across = 1.0, .up = 1.0},
                                    {.across = 0.0, .up = 1.0}};
  std::vector<PlotPlace> outline =
      cut(cut(plot, [low](PlotPlace p) { return p.up - p.across - low; }),
          [high](PlotPlace p) { return high - (p.up - p.across); });
  // A corner of the plot, or a line, is no area.
  if (outline.size() < 3) {
    return std::nullopt;
  }
  return HwmBand{.outline = std::move(outline),
                 .upper = in_plot(1.0, high),
                 .lower = in_plot(1.0, low)};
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

/// A mark's heights in the order a step goes by, then its place in the file.
using StepKey = std::tuple<double, double, std::uint32_t>;

/// By the observed height for a step sideways, else by the modeled one; nullopt
/// for a dry mark.
[[nodiscard]] std::optional<StepKey> step_key(
    std::span<const core::HighWaterMark> marks, std::uint32_t i,
    bool sideways) {
  return modeled_height(marks[i]).transform([&](core::Length modeled) {
    const double across = marks[i].observed.as(core::LengthUnit::meter);
    const double up = modeled.as(core::LengthUnit::meter);
    return sideways ? StepKey{across, up, i} : StepKey{up, across, i};
  });
}

/// The least of `keys` above `here`, or of all without it.
[[nodiscard]] std::optional<StepKey> least_above(
    const std::vector<StepKey>& keys, const std::optional<StepKey>& here) {
  auto above = keys | std::views::filter([&here](const StepKey& key) {
                 return not here or key > *here;
               });
  const auto least = std::ranges::min_element(above);
  return least != above.end() ? std::optional{*least} : std::nullopt;
}
/// The greatest of `keys` below `here`, or of all without it.
[[nodiscard]] std::optional<StepKey> greatest_below(
    const std::vector<StepKey>& keys, const std::optional<StepKey>& here) {
  auto below = keys | std::views::filter([&here](const StepKey& key) {
                 return not here or key < *here;
               });
  const auto greatest = std::ranges::max_element(below);
  return greatest != below.end() ? std::optional{*greatest} : std::nullopt;
}

/// The marks' places in the file.
[[nodiscard]] auto places_of(std::span<const core::HighWaterMark> marks) {
  return std::views::iota(std::uint32_t{0},
                          static_cast<std::uint32_t>(marks.size()));
}

}  // namespace

std::optional<HwmTotals::Heights> join(
    const std::optional<HwmTotals::Heights>& a,
    const std::optional<HwmTotals::Heights>& b) noexcept {
  if (not a or not b) {
    return a ? a : b;
  }
  return HwmTotals::Heights{.lowest = std::min(a->lowest, b->lowest),
                            .highest = std::max(a->highest, b->highest)};
}

HwmTotals hwm_totals(std::span<const core::HighWaterMark> marks) {
  const auto heights_of = [](const core::HighWaterMark& mark) {
    return modeled_height(mark).transform([&mark](core::Length modeled) {
      const auto [low, high] = std::minmax({mark.observed, modeled});
      return HwmTotals::Heights{.lowest = low, .highest = high};
    });
  };
  return {.moments = core::wet_moments(marks),
          .heights = std::ranges::fold_left(
              marks | std::views::transform(heights_of),
              std::optional<HwmTotals::Heights>{},
              [](const auto& a, const auto& b) { return join(a, b); })};
}

std::optional<PlotPlace> HwmAxes::place(
    const core::HighWaterMark& mark) const noexcept {
  return modeled_height(mark).transform(
      [&](core::Length modeled) { return place(mark.observed, modeled); });
}

HwmPlot hwm_plot(const HwmTotals& totals, const HwmPlotSettings& settings,
                 core::LengthUnit unit) {
  std::expected<core::HwmStats, core::HwmStatsError> stats =
      core::hwm_stats(totals.moments, settings.intercept);
  const std::optional<HwmAxes> axes = axes_of(totals.heights, unit);
  if (not stats or not axes) {
    return {.stats = std::move(stats),
            .axes = axes,
            .regression = std::nullopt,
            .band = std::nullopt};
  }
  const auto band = [&](core::MarkBand deviations) {
    return stats->error_stddev.and_then([&](core::Length deviation) {
      return band_around(share_of(*axes, stats->mean_error),
                         static_cast<double>(std::to_underlying(deviations)) *
                             share_of(*axes, deviation));
    });
  };
  const std::optional<PlotSegment> regression =
      regression_in(*axes, stats->fit);
  std::optional<HwmBand> around = settings.band.and_then(band);
  return {.stats = std::move(stats),
          .axes = axes,
          .regression = regression,
          .band = std::move(around)};
}

HwmDiscs hwm_discs(std::span<const core::HighWaterMark> marks,
                   std::span<const core::HwmCategory> categories,
                   const HwmAxes& axes, double side_px) {
  assert(marks.size() == categories.size());
  struct Disc {
    /// The class, then the pixel's column and row.
    std::tuple<std::size_t, std::int64_t, std::int64_t> pixel;
    PlotPlace at;
  };
  // The axes hold every wet mark, so each share is in [0, 1].
  const auto pixel_of = [side = std::clamp(side_px, 1.0, 1e6)](double share) {
    return static_cast<std::int64_t>(share * side);
  };
  const auto disc_of = [&](const auto& mark_in_class) {
    const core::HighWaterMark& mark = std::get<0>(mark_in_class);
    const core::HwmCategory category = std::get<1>(mark_in_class);
    return core::class_index(category).and_then([&](std::size_t index) {
      return axes.place(mark).transform([&](const PlotPlace& at) {
        return Disc{.pixel = {index, pixel_of(at.across), pixel_of(at.up)},
                    .at = at};
      });
    });
  };
  std::vector<Disc> discs =
      core::filter_map(std::views::zip(marks, categories), disc_of);
  // Stable, so that the first of the file is the one that stays.
  std::ranges::stable_sort(discs, std::ranges::less{}, &Disc::pixel);
  const auto repeated =
      std::ranges::unique(discs, std::ranges::equal_to{}, &Disc::pixel);
  HwmDiscs out;
  std::ranges::for_each(discs.begin(), repeated.begin(), [&out](const Disc& d) {
    out.at(std::get<0>(d.pixel)).push_back(d.at);
  });
  return out;
}

std::optional<std::uint32_t> nearest_mark(
    std::span<const core::HighWaterMark> marks, const HwmAxes& axes,
    PlotPlace at, double reach) {
  // A dry mark is farther than any.
  const auto distance = [&](std::uint32_t i) {
    return axes.place(marks[i])
        .transform([&at](const PlotPlace& place) {
          return std::hypot(place.across - at.across, place.up - at.up);
        })
        .value_or(std::numeric_limits<double>::infinity());
  };
  const auto places = places_of(marks);
  const auto nearest =
      std::ranges::min_element(places, std::ranges::less{}, distance);
  return nearest != places.end() and distance(*nearest) <= reach
             ? std::optional{*nearest}
             : std::nullopt;
}

std::optional<std::uint32_t> stepped_mark(
    std::span<const core::HighWaterMark> marks,
    std::optional<std::uint32_t> from, PlotStep step) {
  const bool sideways = step != PlotStep::down and step != PlotStep::up;
  const auto key_of = [marks, sideways](std::uint32_t i) {
    return step_key(marks, i, sideways);
  };
  const std::vector<StepKey> keys = core::filter_map(places_of(marks), key_of);
  const std::optional<StepKey> here =
      from and *from < marks.size() ? key_of(*from) : std::nullopt;
  const auto found = [&]() -> std::optional<StepKey> {
    switch (step) {
      case PlotStep::right:
      case PlotStep::up:
        return least_above(keys, here);
      case PlotStep::left:
      case PlotStep::down:
        return greatest_below(keys, here);
      case PlotStep::first:
        return least_above(keys, std::nullopt);
      case PlotStep::last:
        return greatest_below(keys, std::nullopt);
    }
    std::unreachable();
  }();
  // None on the way: at its end already.
  return found.or_else([&here] { return here; })
      .transform(
          [](const StepKey& key) { return std::get<std::uint32_t>(key); });
}

}  // namespace mov::view
