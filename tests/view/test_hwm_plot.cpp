// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The scatter plot of high-water marks as values: its axes, the regression and
// the band cut at the plot's sides, the discs, and the ways to a mark.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <limits>
#include <numbers>
#include <optional>
#include <random>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "../core/golden_fixture.hpp"
#include "../core/hwm_fixture.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
#include "mov/view/hwm_payload.hpp"
#include "mov/view/hwm_plot.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/value_axis.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using Catch::Matchers::WithinAbs;
using core::HighWaterMark;
using core::Intercept;
using core::LengthUnit;
using core::MarkBand;
using mov::test::must;
using view::HwmPlot;
using view::HwmPlotSettings;
using view::PlotPlace;
using view::PlotSegment;
using view::PlotStep;

constexpr double close = 1e-12;

[[nodiscard]] core::Length metres(double v) {
  return core::Length::in(v, LengthUnit::meter);
}
/// `modeled` nullopt where the model is dry.
[[nodiscard]] HighWaterMark mark(double observed,
                                 std::optional<double> modeled) {
  return {.location = core::Location::make({.lat = 30.0, .lon = -87.0}).value(),
          .ground = metres(0.0),
          .observed = metres(observed),
          .modeled = modeled ? core::WetDry{core::Wet{metres(*modeled)}}
                             : core::WetDry{core::Dry{}}};
}
[[nodiscard]] HwmPlot plot_of(const std::vector<HighWaterMark>& marks,
                              HwmPlotSettings settings = {},
                              LengthUnit unit = LengthUnit::meter) {
  return view::hwm_plot(view::hwm_totals(marks), settings, unit);
}
[[nodiscard]] double slope_of(const PlotSegment& s) {
  return (s.to.up - s.from.up) / (s.to.across - s.from.across);
}
[[nodiscard]] bool in_square(PlotPlace p) {
  return p.across >= 0.0 and p.across <= 1.0 and p.up >= 0.0 and p.up <= 1.0;
}
[[nodiscard]] bool on_side(PlotPlace p) {
  const auto at_end = [](double v) {
    return std::abs(v) < close or std::abs(v - 1.0) < close;
  };
  return at_end(p.across) or at_end(p.up);
}
/// `n` marks about the 1:1 line, some dry and some twice; the same each time.
[[nodiscard]] std::vector<HighWaterMark> many_marks(std::size_t n) {
  std::seed_seq seed{7};
  std::mt19937 random{seed};
  // Tenths, so that heights repeat.
  std::uniform_int_distribution<int> observed{0, 60};
  std::uniform_int_distribution<int> error{-15, 15};
  std::vector<HighWaterMark> marks(n, mark(0.0, 0.0));
  std::ranges::generate(marks, [&] {
    const double o = observed(random) / 10.0;
    const int e = error(random);
    return mark(o, e == 0 ? std::nullopt : std::optional{o + (e / 10.0)});
  });
  return marks;
}

}  // namespace

// ---- The axes ----

TEST_CASE("the axes are one scale that ends on labeled heights",
          "[view][hwm_plot]") {
  const HwmPlot plot = plot_of({mark(1.1, 0.33), mark(4.1, 4.64)});
  const view::HwmAxes axes = must(plot.axes);
  CHECK(axes.range.min() == 0.0);
  CHECK(axes.range.max() == 5.0);
  CHECK(must(axes.place(mark(1.0, 4.0))) ==
        PlotPlace{.across = 0.2, .up = 0.8});
  CHECK_FALSE(axes.place(mark(1.0, std::nullopt)));
}

TEST_CASE("zero is on the axes where the marks are near it",
          "[view][hwm_plot]") {
  // Inland, far above the sea.
  const auto high = must(plot_of({mark(31.2, 30.9), mark(34.0, 34.8)}).axes);
  CHECK(high.range.min() == 30.0);
  CHECK(high.range.max() == 35.0);
  const auto below = must(plot_of({mark(-3.0, -1.0), mark(-2.0, -4.0)}).axes);
  CHECK(below.range.min() == -4.0);
  CHECK(below.range.max() == 0.0);
  const auto across = must(plot_of({mark(-1.0, 2.0)}).axes);
  CHECK(across.range.contains(0.0));
}

TEST_CASE("no mark is in a corner of the plot", "[view][hwm_plot]") {
  // The heights end on whole steps, and one mark has the lowest and the
  // highest.
  const auto [observed, modeled] =
      GENERATE(table<double, double>({{3.0, 3.5},
                                      {3.5, 3.0},
                                      {-1.0, 2.0},
                                      {30.0, 35.0},
                                      // On a step, but no double is.
                                      {0.8, 1.2},
                                      {1.2, 0.8},
                                      {0.8, 1.4}}));
  CAPTURE(observed, modeled);
  const HwmPlot plot = plot_of({mark(observed, modeled)});
  const PlotPlace at = must(must(plot.axes).place(mark(observed, modeled)));
  CHECK(at.across > 0.0);
  CHECK(at.across < 1.0);
  CHECK(at.up > 0.0);
  CHECK(at.up < 1.0);
  CHECK(plot.regression);
}

TEST_CASE("no height in tenths puts its mark in a corner", "[view][hwm_plot]") {
  const LengthUnit unit = GENERATE(LengthUnit::meter, LengthUnit::foot);
  std::vector<std::string> in_a_corner;
  for (int low = 1; low < 60; ++low) {
    for (int high = low + 1; high <= 60; ++high) {
      HighWaterMark m = mark(0.0, 0.0);
      m.observed = core::Length::in(low / 10.0, unit);
      m.modeled = core::Wet{core::Length::in(high / 10.0, unit)};
      const HwmPlot plot = plot_of({m}, {}, unit);
      const auto axes = must(plot.axes);
      const PlotPlace at = must(axes.place(m));
      // Where zero is, a corner is no loss: the line through it is the axis.
      if ((at.across < 1e-9 and at.up > 1.0 - 1e-9) or not plot.regression) {
        in_a_corner.push_back(std::format("{} {}", low, high));
      }
    }
  }
  CHECK(in_a_corner == std::vector<std::string>{});
}

TEST_CASE("the axes are in the unit asked for", "[view][hwm_plot]") {
  const std::vector marks{mark(1.1, 0.33), mark(4.1, 4.64)};
  const auto axes = must(plot_of(marks, {}, LengthUnit::foot).axes);
  CHECK(axes.unit == LengthUnit::foot);
  CHECK(axes.range.max() >= 4.64 / 0.3048);
  // The regression crosses the plot at the same slope.
  CHECK_THAT(slope_of(must(plot_of(marks, {}, LengthUnit::foot).regression)),
             WithinAbs(slope_of(must(plot_of(marks).regression)), close));
}

TEST_CASE("one mark, and marks all alike, have axes", "[view][hwm_plot]") {
  const std::vector<HighWaterMark> marks =
      GENERATE(std::vector{mark(2.77, 2.77)}, std::vector{mark(0.0, 0.0)},
               std::vector{mark(3.0, 3.0), mark(3.0, 3.0)},
               std::vector{mark(-9999.0, 9999.0)});
  const auto axes = must(plot_of(marks).axes);
  CHECK(axes.range.min() < axes.range.max());
  CHECK(std::ranges::all_of(marks, [&](const HighWaterMark& m) {
    return in_square(must(axes.place(m)));
  }));
}

TEST_CASE("the range of whole steps", "[view][value_axis]") {
  const auto steps = [](double lo, double hi) {
    return must(view::on_whole_steps(core::ValueRange{.min = lo, .max = hi}, 6))
        .range;
  };
  CHECK(steps(0.0, 4.64).max() == 5.0);
  CHECK(steps(0.33, 4.64).min() == 0.0);
  // Alone on a step, and at the largest double: autoscale's.
  CHECK(steps(2.0, 2.0) ==
        must(view::autoscale(core::ValueRange{.min = 2.0, .max = 2.0})));
  const core::ValueRange all{.min = std::numeric_limits<double>::lowest(),
                             .max = std::numeric_limits<double>::max()};
  CHECK(steps(all.min, all.max) == must(view::autoscale(all)));
  CHECK_FALSE(view::on_whole_steps(std::nullopt, 6));
  CHECK_FALSE(view::on_whole_steps(
      core::ValueRange{.min = 0.0,
                       .max = std::numeric_limits<double>::infinity()},
      6));
  // No room for one interval is no reason for no range.
  const auto narrow =
      must(view::on_whole_steps(core::ValueRange{.min = 1.0, .max = 2.0}, 0));
  CHECK(narrow.range.contains(1.0));
  CHECK(narrow.range.contains(2.0));
}

TEST_CASE("an axis of whole steps has a tick at each end",
          "[view][value_axis]") {
  const auto [lo, hi] =
      GENERATE(table<double, double>({{0.0, 4.64},
                                      {0.0, 12.3},
                                      {-1.7, 0.4},
                                      {101.2, 101.9},
                                      {0.0, 7000.0},
                                      // On a step, but no double is.
                                      {3.4, 4.4},
                                      {1.4, 1.5}}));
  CAPTURE(lo, hi);
  const auto axis =
      must(view::on_whole_steps(core::ValueRange{.min = lo, .max = hi}, 6));
  const auto values = axis.ticks.values();
  CHECK(values.front() == axis.range.min());
  CHECK(values.back() == axis.range.max());
  CHECK(axis.ticks.count() >= 4);
  CHECK(axis.ticks.count() <= 8);
}

TEST_CASE("an axis in tenths has a tick at each end and holds the heights",
          "[view][value_axis]") {
  std::vector<std::string> without;
  for (int low = -150; low < 150; ++low) {
    for (int high = low + 1; high <= 150; ++high) {
      const core::ValueRange heights{.min = low / 10.0, .max = high / 10.0};
      const auto axis = must(view::on_whole_steps(heights, 7));
      const auto values = axis.ticks.values();
      if (values.front() != axis.range.min() or
          values.back() != axis.range.max() or
          not axis.range.contains(heights.min) or
          not axis.range.contains(heights.max)) {
        without.push_back(std::format("{} {}", low, high));
      }
    }
  }
  CHECK(without == std::vector<std::string>{});
}

// ---- The regression ----

TEST_CASE("the drawn line is the golden file's fit", "[view][hwm_plot]") {
  const std::string name = GENERATE(as<std::string>{}, "hwm_basic.csv",
                                    "hwm_ft.csv", "hwm_ties.csv");
  const Intercept intercept =
      GENERATE(Intercept::free, Intercept::through_origin);
  CAPTURE(name, intercept);
  const auto marks = mov::test::load_hwm_csv(
      name, name == "hwm_ft.csv" ? LengthUnit::foot : LengthUnit::meter);
  const mov::test::Golden golden{"core/hwm", name};
  const bool free = intercept == Intercept::free;
  const double slope = golden.number(free ? "free.slope" : "origin.slope");
  const double at_zero = free ? golden.number("free.intercept") : 0.0;

  const HwmPlot plot = plot_of(marks, {.intercept = intercept});
  const auto axes = must(plot.axes);
  const auto line = must(plot.regression);
  const double width = axes.range.max() - axes.range.min();
  for (const PlotPlace& end : {line.from, line.to}) {
    CHECK(in_square(end));
    CHECK(on_side(end));
    const double observed = axes.range.min() + (end.across * width);
    const double modeled = axes.range.min() + (end.up * width);
    CHECK_THAT(modeled, WithinAbs(at_zero + (slope * observed), 1e-9));
  }
}

TEST_CASE("the regression is cut at every side", "[view][hwm_plot]") {
  // The two marks give the line; the others widen the axes to 0 .. 10.
  struct Row {
    double slope;
    double intercept;
    PlotPlace from;
    PlotPlace to;
  };
  const Row row = GENERATE(
      Row{2.0, 0.0, {0.0, 0.0}, {0.5, 1.0}},    // out at the top
      Row{0.5, 0.0, {0.0, 0.0}, {1.0, 0.5}},    // out at the right
      Row{1.0, -5.0, {0.5, 0.0}, {1.0, 0.5}},   // in at the floor
      Row{-1.0, 15.0, {0.5, 1.0}, {1.0, 0.5}},  // in at the top, falling
      Row{-2.0, 10.0, {0.0, 1.0}, {0.5, 0.0}},  // out at the floor
      Row{0.0, 3.0, {0.0, 0.3}, {1.0, 0.3}});   // level
  CAPTURE(row.slope, row.intercept);
  // Marks on the line, inside the plot: the fit is exact, and the axes are
  // made by the first and last of them.
  const auto on_line = [&](double across) {
    return mark(across, row.intercept + (row.slope * across));
  };
  const double a = row.from.across * 10.0;
  const double b = row.to.across * 10.0;
  const std::vector marks{on_line(a), on_line(b), on_line((a + b) / 2.0)};
  const HwmPlot plot = plot_of(marks, {.intercept = Intercept::free});
  const auto axes = must(plot.axes);
  REQUIRE(axes.range.min() == 0.0);
  REQUIRE(axes.range.max() == 10.0);
  const auto line = must(plot.regression);
  CHECK_THAT(line.from.across, WithinAbs(row.from.across, close));
  CHECK_THAT(line.from.up, WithinAbs(row.from.up, close));
  CHECK_THAT(line.to.across, WithinAbs(row.to.across, close));
  CHECK_THAT(line.to.up, WithinAbs(row.to.up, close));
}

// ---- The band ----

TEST_CASE("the band lies around the mean error", "[view][hwm_plot]") {
  // Errors 0 and 2: mean 1, deviation sqrt(2).
  const std::vector marks{mark(0.0, 0.0), mark(8.0, 10.0)};
  const MarkBand width =
      GENERATE(MarkBand::one, MarkBand::two, MarkBand::three);
  const HwmPlot plot = plot_of(marks, {.band = width});
  const double half = std::to_underlying(width) * std::numbers::sqrt2 / 10.0;
  const view::HwmBand band = must(plot.band);
  const auto upper = must(band.upper);
  const auto lower = must(band.lower);
  CHECK_THAT(upper.from.up - upper.from.across, WithinAbs(0.1 + half, close));
  CHECK_THAT(upper.to.up - upper.to.across, WithinAbs(0.1 + half, close));
  CHECK_THAT(lower.from.up - lower.from.across, WithinAbs(0.1 - half, close));
  CHECK_THAT(slope_of(upper), WithinAbs(1.0, 1e-9));
  // Its outline: inside the plot, no farther than the limits, and it holds the
  // ends of both.
  CHECK(band.outline.size() >= 4);
  CHECK(std::ranges::all_of(band.outline, [&](PlotPlace p) {
    const double off = p.up - p.across - 0.1;
    return in_square(p) and std::abs(off) <= half + close;
  }));
  const auto has = [&](PlotPlace end) {
    return std::ranges::any_of(band.outline, [&](PlotPlace p) {
      return std::hypot(p.across - end.across, p.up - end.up) < close;
    });
  };
  CHECK(has(upper.from));
  CHECK(has(upper.to));
  CHECK(has(lower.from));
  CHECK(has(lower.to));
}

TEST_CASE("the band can be off, wider than the plot, or not known",
          "[view][hwm_plot]") {
  const std::vector marks{mark(0.0, 0.0), mark(8.0, 10.0)};
  const HwmPlot off = plot_of(marks, {.band = std::nullopt});
  CHECK_FALSE(off.band);
  CHECK(off.regression);
  // All of the plot.
  const auto wide = must(
      plot_of({mark(0.0, 10.0), mark(10.0, 0.0)}, {.band = MarkBand::three})
          .band);
  CHECK(wide.outline.size() == 4);
  CHECK_FALSE(wide.upper);
  CHECK_FALSE(wide.lower);
  // One mark has no deviation.
  CHECK_FALSE(plot_of({mark(1.0, 2.0)}).band);
}

TEST_CASE("equal errors have no band and no limits", "[view][hwm_plot]") {
  // The errors of the second marks are 0.2 in decimals only: their doubles
  // differ, so the deviation is not quite zero.
  const std::vector<HighWaterMark> marks =
      GENERATE(std::vector{mark(1.0, 2.0), mark(2.0, 3.0)},
               std::vector{mark(1.0, 1.2), mark(2.0, 2.2), mark(0.1, 0.3)});
  const HwmPlot plot = plot_of(marks);
  CHECK(plot.stats.value().error_stddev);
  CHECK_FALSE(plot.band);
}

// ---- What the statistics say ----

TEST_CASE("the plot has what the statistics leave it", "[view][hwm_plot]") {
  const Intercept fit = GENERATE(Intercept::free, Intercept::through_origin);
  CAPTURE(fit);
  const HwmPlotSettings settings{.intercept = fit};
  SECTION("no mark, or none wet") {
    const std::vector dry(12, mark(1.0, std::nullopt));
    const HwmPlot plot = plot_of(dry, settings);
    CHECK(plot.stats.error() == core::HwmStatsError{core::NoWetMarks{12}});
    CHECK_FALSE(plot.axes);
    CHECK_FALSE(plot.regression);
    CHECK_FALSE(plot.band);
    CHECK_FALSE(plot_of({}, settings).axes);
  }
  SECTION("one wet mark") {
    const HwmPlot plot =
        plot_of({mark(3.0, 3.5), mark(1.0, std::nullopt)}, settings);
    CHECK(plot.axes);
    CHECK(plot.regression.has_value() == (fit == Intercept::through_origin));
    CHECK(plot.stats.has_value() == (fit == Intercept::through_origin));
  }
  SECTION("all observed heights equal") {
    const HwmPlot plot = plot_of({mark(2.0, 3.0), mark(2.0, 1.0)}, settings);
    CHECK(plot.axes);
    CHECK(plot.regression.has_value() == (fit == Intercept::through_origin));
  }
  SECTION("all observed heights zero") {
    const HwmPlot plot = plot_of({mark(0.0, 3.0), mark(0.0, 1.0)}, settings);
    CHECK(plot.axes);
    CHECK_FALSE(plot.regression);
    CHECK(plot.stats.error() ==
          core::HwmStatsError{core::DegenerateObserved{}});
  }
}

TEST_CASE("the totals are the marks' statistics", "[view][hwm_plot]") {
  const auto marks = many_marks(500);
  const Intercept fit = GENERATE(Intercept::free, Intercept::through_origin);
  CHECK(plot_of(marks, {.intercept = fit}).stats ==
        core::hwm_stats(marks, fit));
}

TEST_CASE("the heights of two halves joined are the heights of all",
          "[view][hwm_plot]") {
  const auto marks = many_marks(500);
  const auto all = view::hwm_totals(marks).heights;
  const auto heights_of = [&marks](std::size_t first, std::size_t last) {
    return view::hwm_totals(std::span{marks}.subspan(first, last - first))
        .heights;
  };
  const std::size_t half = GENERATE(0UZ, 1UZ, 250UZ, 500UZ);
  CHECK(join(heights_of(0, half), heights_of(half, 500)) == all);
  CHECK(join(heights_of(half, 500), heights_of(0, half)) == all);
  // A dry mark is nothing to it.
  const std::vector dry{mark(99.0, std::nullopt)};
  CHECK_FALSE(view::hwm_totals(dry).heights);
}

// ---- The discs ----

TEST_CASE("each class has its marks' discs, one for a pixel",
          "[view][hwm_plot]") {
  const auto marks = many_marks(2'000);
  const auto classes = core::ErrorClasses::meters_default();
  const auto sorted = view::hwm_payload(view::LayerId{1}, marks, classes);
  const auto axes = must(plot_of(marks).axes);
  const double side = GENERATE(40.0, 270.0, 1'000.0);
  const view::HwmDiscs discs =
      view::hwm_discs(marks, sorted.categories(), axes, side);
  const auto pixel = [side](PlotPlace p) {
    return std::pair{static_cast<int>(p.across * side),
                     static_cast<int>(p.up * side)};
  };
  for (std::size_t c = 0; c < discs.size(); ++c) {
    CAPTURE(c, side);
    std::set<std::pair<int, int>> wanted;
    for (std::size_t i = 0; i < marks.size(); ++i) {
      if (core::class_index(sorted.categories()[i]) == c) {
        wanted.insert(pixel(must(axes.place(marks[i]))));
      }
    }
    const auto drawn =
        core::to_vector(discs.at(c) | std::views::transform(pixel));
    CHECK(drawn.size() == wanted.size());
    CHECK(std::set(drawn.begin(), drawn.end()) == wanted);
  }
}

TEST_CASE("the classes are drawn from the middle outwards",
          "[view][hwm_plot]") {
  using enum core::HwmCategory;
  CHECK(view::hwm_drawing_order ==
        std::array{bin3, bin4, bin2, bin5, bin1, bin6, bin0, bin7});
}

TEST_CASE("the first mark of the file stands for those on its pixel",
          "[view][hwm_plot]") {
  const std::vector marks{mark(1.004, 1.0), mark(1.0, 1.0), mark(0.0, 10.0)};
  const std::vector categories{core::HwmCategory::bin4, core::HwmCategory::bin4,
                               core::HwmCategory::bin7};
  const auto axes = must(plot_of(marks).axes);
  const auto discs = view::hwm_discs(marks, categories, axes, 100.0);
  CHECK(discs[4] == std::vector{must(axes.place(marks[0]))});
  CHECK(discs[7].size() == 1);
  // A plot that is not laid out yet is one pixel.
  CHECK(view::hwm_discs(marks, categories, axes, 0.0)[4].size() == 1);
}

// ---- The ways to a mark ----

TEST_CASE("the nearest mark is found within reach", "[view][hwm_plot]") {
  const auto marks = many_marks(300);
  const auto axes = must(plot_of(marks).axes);
  const double across = GENERATE(0.0, 0.31, 0.5, 0.92);
  const double up = GENERATE(0.0, 0.29, 0.55, 1.0);
  const double reach = GENERATE(0.02, 0.2);
  const PlotPlace at{.across = across, .up = up};
  const auto distance = [&](std::size_t i) {
    const auto place = axes.place(marks[i]);
    return place ? std::hypot(place->across - across, place->up - up)
                 : std::numeric_limits<double>::infinity();
  };
  std::vector<double> distances;
  std::ranges::transform(std::views::iota(std::size_t{0}, marks.size()),
                         std::back_inserter(distances), distance);
  const double least =
      std::ranges::fold_left(distances, std::numeric_limits<double>::infinity(),
                             [](double a, double b) { return std::min(a, b); });
  const auto first = std::ranges::distance(distances.begin(),
                                           std::ranges::find(distances, least));
  const auto found = view::nearest_mark(marks, axes, at, reach);
  CHECK(found == (least <= reach
                      ? std::optional{static_cast<std::uint32_t>(first)}
                      : std::nullopt));
}

TEST_CASE("of marks at one place the first of the file is the nearest",
          "[view][hwm_plot]") {
  const std::vector marks{mark(5.0, std::nullopt), mark(2.0, 3.0),
                          mark(2.0, 3.0)};
  const auto axes = must(plot_of(marks).axes);
  CHECK(view::nearest_mark(marks, axes, must(axes.place(marks[2])), 0.1) == 1);
  CHECK(view::nearest_mark(marks, axes, must(axes.place(marks[2])), 0.0) == 1);
}

TEST_CASE("a step to the right passes every wet mark once",
          "[view][hwm_plot]") {
  const auto marks = many_marks(400);
  const PlotStep forward = GENERATE(PlotStep::right, PlotStep::up);
  const PlotStep back =
      forward == PlotStep::right ? PlotStep::left : PlotStep::down;
  const auto wet = static_cast<std::size_t>(
      std::ranges::count_if(marks, [](const HighWaterMark& m) {
        return std::holds_alternative<core::Wet>(m.modeled);
      }));
  std::vector<std::uint32_t> way{
      must(view::stepped_mark(marks, std::nullopt, forward))};
  for (std::size_t i = 1; i < wet; ++i) {
    way.push_back(must(view::stepped_mark(marks, way.back(), forward)));
  }
  CHECK(std::set(way.begin(), way.end()).size() == wet);
  // The end is the end, and the same way leads back.
  CHECK(view::stepped_mark(marks, way.back(), forward) == way.back());
  CHECK(view::stepped_mark(marks, std::nullopt, back) == way.back());
  CHECK(std::ranges::equal(way | std::views::drop(1),
                           way | std::views::take(wet - 1), {},
                           [&](std::uint32_t i) {
                             return must(view::stepped_mark(marks, i, back));
                           }));
  // It goes by the height.
  CHECK(std::ranges::is_sorted(way, {}, [&](std::uint32_t i) {
    return forward == PlotStep::right ? marks[i].observed.as(LengthUnit::meter)
                                      : std::get<core::Wet>(marks[i].modeled)
                                            .elevation.as(LengthUnit::meter);
  }));
}

TEST_CASE("the ends, a dry mark, and no mark", "[view][hwm_plot]") {
  const std::vector marks{mark(2.0, 9.0), mark(1.0, 3.0), mark(5.0, 1.0),
                          mark(0.0, std::nullopt)};
  CHECK(view::stepped_mark(marks, 0, PlotStep::first) == 1);
  CHECK(view::stepped_mark(marks, 0, PlotStep::last) == 2);
  CHECK(view::stepped_mark(marks, 1, PlotStep::right) == 0);
  CHECK(view::stepped_mark(marks, 1, PlotStep::up) == 0);
  CHECK(view::stepped_mark(marks, 1, PlotStep::down) == 2);
  // A dry mark is not in the plot: as from nowhere.
  CHECK(view::stepped_mark(marks, 3, PlotStep::right) == 1);
  CHECK(view::stepped_mark(marks, 3, PlotStep::left) == 2);
  // Nor is one that is not there.
  CHECK(view::stepped_mark(marks, 99, PlotStep::up) == 2);
  const std::vector dry{mark(0.0, std::nullopt)};
  CHECK_FALSE(view::stepped_mark(dry, std::nullopt, PlotStep::right));
  CHECK_FALSE(view::stepped_mark(dry, 0, PlotStep::first));
  CHECK_FALSE(view::stepped_mark({}, std::nullopt, PlotStep::last));
  CHECK_FALSE(view::nearest_mark({}, must(plot_of(marks).axes),
                                 {.across = 0.5, .up = 0.5}, 1.0));
}
