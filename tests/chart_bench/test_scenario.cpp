// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <numeric>
#include <ranges>
#include <span>
#include <string_view>
#include <vector>

#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/axis_key.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"
#include "scenario.hpp"

namespace {

using namespace mov::bench;
using namespace std::chrono_literals;
using Catch::Approx;
namespace core = mov::core;
namespace view = mov::view;

constexpr core::Time year_start{
    std::chrono::sys_days{std::chrono::year{2025} / 1 / 1}};

const Scenario& scenario(std::string_view name) {
  const auto found = std::ranges::find(scenarios, name, &Scenario::name);
  REQUIRE(found != scenarios.end());
  return *found;
}

Scenario minutes(std::size_t samples, Gaps gaps) {
  return {.name = "test",
          .what = "",
          .series = 6,
          .step = 1min,
          .samples = samples,
          .gaps = gaps};
}

std::size_t missing(std::span<const core::Sample> samples) {
  return static_cast<std::size_t>(
      std::ranges::count_if(samples, &core::Sample::is_missing));
}

// Stretches of missing samples.
std::size_t gaps_in(std::span<const core::Sample> samples) {
  return std::transform_reduce(
      samples.begin(), samples.end() - 1, samples.begin() + 1, std::size_t{0},
      std::plus{}, [](const core::Sample& before, const core::Sample& after) {
        return not before.is_missing() and after.is_missing() ? 1U : 0U;
      });
}

}  // namespace

TEST_CASE("make_series has a sample a step, on every platform the same",
          "[chart_bench][data]") {
  // Golden values from an independent MT19937 written from the standard's
  // algorithm (its 10000th output for the default seed is 4123659995) and
  // Python's math.sin. mt19937's output is fixed by the standard; std::sin
  // may differ in the last bits.
  Scenario ten = minutes(10, Gaps::none);
  ten.step = 52'560min;  // a tenth of a year
  const view::ShownSeries series = make_series(ten, 1);
  const auto times = series.series().times();
  const auto samples = series.series().samples();
  REQUIRE(samples.size() == 10);
  CHECK(times.front() == year_start);
  CHECK(times.back() == year_start + (9 * ten.step));
  CHECK(samples[0].value().value_or(99.0) == Approx(0.1781764254).margin(1e-9));
  CHECK(samples[7].value().value_or(99.0) ==
        Approx(-0.1212303127).margin(1e-9));
}

TEST_CASE("The parts of a gauge add up", "[chart_bench][data]") {
  const Scenario& card = scenario("card");
  CHECK(make_series(card, 0).role() == view::SeriesRole::observed);
  CHECK(make_series(card, 1).role() == view::SeriesRole::predicted);
  CHECK(make_series(card, 2).role() == view::SeriesRole::residual);
  const auto values = [&card](std::size_t index) {
    const view::ShownSeries series = make_series(card, index);
    return core::to_vector(series.series().samples() |
                           std::views::transform([](core::Sample s) {
                             return s.value().value_or(99.0);
                           }));
  };
  const std::vector<double> predicted = values(1);
  std::vector<double> sum = values(2);
  std::ranges::transform(sum, predicted, sum.begin(), std::plus{});
  CHECK(std::ranges::equal(values(0), sum, [](double observed, double both) {
    return observed == Approx(both).margin(1e-9);
  }));
  CHECK(make_series(scenario("predicted"), 4).role() ==
        view::SeriesRole::predicted);
}

TEST_CASE("The predictions of a year are solid, and those of 60 days dashed",
          "[chart_bench][data]") {
  const auto dashed = [](std::string_view name, double width_px) {
    const Scenario& s = scenario(name);
    return view::dashes_show(
        make_series(s, 0).swing(), s.pan.value(),
        {.width_px = width_px, .line_px = view::LineWidths{}.other});
  };
  CHECK_FALSE(dashed("predicted", 1280.0));
  // Alone, and with the value labels beside them.
  CHECK(dashed("dashes", 1280.0));
  CHECK(dashed("dashes", 1180.0));
  CHECK_FALSE(dashed("dashes", 1000.0));
}

TEST_CASE("The runs' scenarios have about the longest windows of their styles",
          "[chart_bench][data]") {
  const auto drawn = [](std::string_view name, double width_px) {
    const Scenario& s = scenario(name);
    const view::ShownSeries series = make_series(s, 0);
    return view::drawn_pattern(
        view::pattern_of(series.role(), s.line), series.swing(), s.pan.value(),
        {.width_px = width_px, .line_px = view::LineWidths{}.other});
  };
  for (const auto& [name, pattern] :
       {std::pair{"long-dashes", view::LinePattern::long_dashes},
        std::pair{"dots", view::LinePattern::dotted}}) {
    CAPTURE(name);
    CHECK(drawn(name, 1180.0) == pattern);
    CHECK(drawn(name, 1000.0) == view::LinePattern::solid);
  }
}

TEST_CASE("The stations of a scenario share a value axis",
          "[chart_bench][data]") {
  const auto axis = [](std::string_view name, std::uint32_t station) {
    const view::ShownSeries shown = make_series(scenario(name), station);
    return view::axis_key(
        shown.series().meta(),
        view::ProjectStationRef{.layer = view::LayerId{1}, .station = station},
        std::nullopt);
  };
  CHECK(axis("compare", 0) == axis("compare", 1));
  CHECK(axis("predicted", 0) == axis("predicted", 5));
  CHECK_FALSE(axis("card", 0) == axis("card", 2));
}

TEST_CASE("Outages are some 200 a year and 1 % of the samples",
          "[chart_bench][data]") {
  const view::ShownSeries whole = make_series(minutes(525'600, Gaps::none), 2);
  const view::ShownSeries gappy = make_series(d69_scenario, 2);
  const auto all = whole.series().samples();
  const auto kept = gappy.series().samples();
  CHECK(missing(all) == 0);
  CHECK(gaps_in(kept) >= 100);
  CHECK(gaps_in(kept) <= 300);
  CHECK(missing(kept) > 525'600 / 200);
  CHECK(missing(kept) < 525'600 / 50);
  // The samples kept are as they were.
  CHECK(std::ranges::equal(all, kept, [](core::Sample a, core::Sample b) {
    return b.is_missing() or a == b;
  }));
}

TEST_CASE("The regular gaps", "[chart_bench][data]") {
  constexpr std::size_t month = 30 * 1'440;
  const auto samples_of = [](Gaps gaps) {
    const view::ShownSeries series = make_series(minutes(month, gaps), 0);
    const auto samples = series.series().samples();
    return std::vector<core::Sample>(samples.begin(), samples.end());
  };
  const auto six_hourly = samples_of(Gaps::six_hourly);
  CHECK(gaps_in(six_hourly) == 30 * 4);
  CHECK(missing(six_hourly) == 30 * 4 * 30);

  const auto daily = samples_of(Gaps::daily);
  CHECK(gaps_in(daily) == 30);
  CHECK(missing(daily) >= 30 * 8 * 60);

  const auto alternate = samples_of(Gaps::alternate);
  CHECK(missing(alternate) == 0);
  CHECK(static_cast<std::size_t>(std::ranges::count_if(
            alternate, &core::Sample::is_dry)) == month / 2);
}

TEST_CASE("The tour zooms from the whole span to 1/120 of it and back",
          "[chart_bench][script]") {
  CHECK(tour_window(0.0) == WindowShare{.begin = 0.0, .width = 1.0});
  const WindowShare deepest = tour_window(0.5);
  CHECK(deepest.width == Approx(1.0 / 120.0));
  CHECK(deepest.begin + (deepest.width / 2.0) == Approx(0.5));
  CHECK(tour_window(1.0).width == Approx(1.0));
  CHECK(tour_window(-1.0) == tour_window(0.0));
  CHECK(tour_window(2.0) == tour_window(1.0));
}

TEST_CASE("A pan moves by 0.4 % of its window a frame, there and back",
          "[chart_bench][script]") {
  constexpr double width = 0.5;
  CHECK(pan_window(0.0, width).begin == 0.0);
  CHECK(pan_window(1.0, width).begin == Approx(0.002));
  CHECK(pan_window(250.0, width).begin == Approx(0.5));
  CHECK(pan_window(251.0, width).begin == Approx(0.498));
  CHECK(pan_window(500.0, width).begin == Approx(0.0).margin(1e-9));
  CHECK(pan_window(10.0, 1.0) == WindowShare{.begin = 0.0, .width = 1.0});
  CHECK(there_and_back(0.25, 1.0) == 0.25);
  CHECK(there_and_back(1.0, 1.0) == 1.0);
  CHECK(there_and_back(1.75, 1.0) == 0.25);
  CHECK(there_and_back(2.25, 1.0) == 0.25);
}

TEST_CASE("Every scenario's window stays inside the span",
          "[chart_bench][script]") {
  for (const Scenario& s : scenarios) {
    INFO(s.name);
    for (int frame = 0; frame <= 600; ++frame) {
      const WindowShare window = window_at(s, frame, 600.0);
      REQUIRE(window.begin >= 0.0);
      REQUIRE(window.width > 0.0);
      REQUIRE(window.begin + window.width <= 1.0 + 1e-12);
    }
  }
  // The tour starts again, for a pointer that does not wait for the frames.
  CHECK(window_at(d69_scenario, 750.0, 600.0) ==
        window_at(d69_scenario, 150.0, 600.0));
  // All of a year, but for the room to pan in, and 5 days of it.
  CHECK(window_at(scenario("year"), 0.0, 1.0).width == 0.98);
  CHECK(window_at(scenario("five-days"), 0.0, 1.0).width ==
        Approx(5.0 / 365.0));
}
