// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <ranges>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/plot_series.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;
using Catch::Approx;

constexpr core::Time t0{std::chrono::sys_days{std::chrono::year{2025} / 1 / 1}};

constexpr double missing = std::numeric_limits<double>::quiet_NaN();

/// Samples `step` apart from t0.
view::PlotSeries plot_of_samples(const std::vector<core::Sample>& samples,
                                 core::Time::duration step) {
  auto series = core::TimeSeries::make(
      core::to_vector(std::views::iota(std::size_t{0}, samples.size()) |
                      std::views::transform([step](std::size_t i) {
                        return t0 + (static_cast<std::int64_t>(i) * step);
                      })),
      samples, core::SeriesMeta{});
  REQUIRE(series.has_value());
  return view::PlotSeries::make(*series);
}

/// Values `step` apart from t0; Missing for a value that is not finite.
view::PlotSeries plot_of(const std::vector<double>& values,
                         core::Time::duration step = 1h) {
  return plot_of_samples(
      core::to_vector(values | std::views::transform(core::finite_or_missing)),
      step);
}

/// `count` values, each `at` of its index.
template <class At>
std::vector<double> indexed(std::size_t count, At at) {
  return core::to_vector(std::views::iota(std::size_t{0}, count) |
                         std::views::transform([at](std::size_t i) {
                           return static_cast<double>(at(i));
                         }));
}

/// `days` of hourly tides of two constituents, 12.42 and 12 h apart: springs
/// and neaps.
std::vector<double> tides(std::size_t days) {
  return indexed(days * 24, [](std::size_t hour) {
    const double t = 2.0 * std::numbers::pi * static_cast<double>(hour);
    return std::sin(t / 12.42) + (0.4 * std::sin(t / 12.0));
  });
}

/// A plot of the screen's own unit.
constexpr view::DashScale logical(double width) {
  return {.width_px = width, .min_swing_px = view::min_dashed_swing_px};
}

double hours(std::optional<view::SwingTime> swing) {
  return swing ? swing->count() / 3.6e6 : 0.0;
}

}  // namespace

TEST_CASE("The swing time is the time from the bottom of the range to the top",
          "[view][dash]") {
  CHECK(hours(view::swing_time(plot_of({0, 1, 0, 1, 0}))) == Approx(1.0));
  CHECK(hours(view::swing_time(plot_of({0, 1, 2, 3}))) == Approx(3.0));
  // Half a swing counts as half: 1 + 0.5 + 0.5 of the range in three hours.
  CHECK(hours(view::swing_time(plot_of({0, 2, 1, 2}))) == Approx(1.5));
  // Between values: a Missing sample is none.
  CHECK(hours(view::swing_time(plot_of({0, missing, 1}))) == Approx(2.0));
}

TEST_CASE("A line that never goes up or down has no swing time",
          "[view][dash]") {
  CHECK(view::swing_time(plot_of({})) == std::nullopt);
  CHECK(view::swing_time(plot_of({1})) == std::nullopt);
  CHECK(view::swing_time(plot_of({1, 1, 1})) == std::nullopt);
}

TEST_CASE("The swing time of the largest values is finite", "[view][dash]") {
  constexpr double most = std::numeric_limits<double>::max();
  CHECK(hours(view::swing_time(plot_of({-most, most, -most}))) == Approx(1.0));
}

TEST_CASE("Noise on a tide is no swing of its own", "[view][dash]") {
  std::vector<double> values;
  for (std::size_t i = 0; i < std::size_t{30 * 240}; ++i) {
    const double t = 2.0 * std::numbers::pi * static_cast<double>(i) / 124.2;
    values.push_back(std::sin(t) + (i % 2 == 0 ? 0.002 : -0.002));
  }
  // 6.21 hours a swing, 62 steps of 0.004 up and down to each.
  const double swing = hours(view::swing_time(plot_of(values, 6min)));
  CHECK(swing > 5.0);
  CHECK(swing < 6.3);
}

TEST_CASE("Tides are dashed over days and solid over a year", "[view][dash]") {
  const auto swing = view::swing_time(plot_of(tides(365)));
  // Springs swing over the whole range and neaps over less than half of it.
  CHECK(hours(swing) > 6.2);
  CHECK(hours(swing) < 12.4);

  constexpr view::DashScale card = logical(441.0);
  constexpr view::DashScale expanded = logical(1280.0);
  CHECK(view::dashes_show(swing, 24h * 5, card));
  CHECK(view::dashes_show(swing, 24h * 30, expanded));
  CHECK_FALSE(view::dashes_show(swing, 24h * 30, card));
  CHECK_FALSE(view::dashes_show(swing, 24h * 365, card));
  CHECK_FALSE(view::dashes_show(swing, 24h * 365, expanded));
}

TEST_CASE("Gaps are no part of a swing", "[view][dash]") {
  const std::vector<double> year = tides(365);
  const double whole = hours(view::swing_time(plot_of(year)));
  // The year with the samples Missing for which `lost` says so.
  const auto without = [&year](auto lost) {
    std::vector<double> values = year;
    for (std::size_t i = 0; i < values.size(); ++i) {
      if (lost(i)) {
        values[i] = missing;
      }
    }
    return plot_of(values);
  };
  SECTION("Half a year lost") {
    const auto series = without([&](std::size_t i) {
      return i >= year.size() / 4 and i < year.size() * 3 / 4;
    });
    REQUIRE(series.runs().size() == 2);
    CHECK(hours(view::swing_time(series)) == Approx(whole).epsilon(0.02));
  }
  SECTION("Eight hours lost every day") {
    const auto series = without([](std::size_t i) { return i % 24 < 8; });
    REQUIRE(series.runs().size() == 365);
    CHECK(hours(view::swing_time(series)) == Approx(whole).epsilon(0.02));
  }
}

TEST_CASE("Where every value stands alone the whole series counts",
          "[view][dash]") {
  const std::vector<double> year = tides(365);
  std::vector<core::Sample> samples =
      core::to_vector(year | std::views::transform(core::finite_or_missing));
  for (std::size_t i = 1; i < samples.size(); i += 2) {
    samples[i] = core::Dry{};
  }
  const auto series = plot_of_samples(samples, 1h);
  REQUIRE(series.runs().size() == series.size());
  CHECK(hours(view::swing_time(series)) ==
        Approx(hours(view::swing_time(plot_of(year)))).epsilon(0.02));
}

// ---- Laws ----

namespace {

/// Series of several shapes; a sine's extremes are not on its samples.
std::vector<double> shape(int which) {
  switch (which) {
    case 0:
      return tides(30);
    case 1:  // a sawtooth
      return indexed(500, [](std::size_t i) { return i % 7; });
    case 2:  // plateaus
      return indexed(500, [](std::size_t i) { return i / 40 % 3; });
    default:  // one spike
      return indexed(500, [](std::size_t i) { return i == 250 ? 10 : i % 2; });
  }
}

}  // namespace

TEST_CASE("Laws of the swing time", "[view][dash]") {
  const std::vector<double> values = shape(GENERATE(0, 1, 2, 3));
  const auto of = [](const std::vector<double>& v,
                     core::Time::duration step = 1h) {
    return hours(view::swing_time(plot_of(v, step)));
  };
  const auto mapped = [&values](auto f) {
    return core::to_vector(values | std::views::transform(f));
  };
  const double swing = of(values);
  REQUIRE(swing > 0.0);

  // Neither the datum nor the unit matters, nor which way is up.
  CHECK(of(mapped([](double v) { return v + 30.0; })) == Approx(swing));
  CHECK(of(mapped([](double v) { return v * 3.28; })) == Approx(swing));
  CHECK(of(mapped([](double v) { return -v; })) == Approx(swing));
  // Nor the direction of time, whose scale it follows.
  CHECK(of({values.rbegin(), values.rend()}) == Approx(swing));
  CHECK(of(values, 3h) == Approx(3.0 * swing));
  // Samples on the line between two others change nothing.
  std::vector<double> finer{values.front()};
  for (const auto& [from, to] :
       std::views::zip(values, values | std::views::drop(1))) {
    finer.push_back((from + to) / 2.0);
    finer.push_back(to);
  }
  CHECK(of(finer, 30min) == Approx(swing));
  // The line reaches its whole range at least once.
  CHECK(swing <= static_cast<double>(values.size() - 1) * (1.0 + 1e-12));
}

TEST_CASE("Laws of the dashes' rule", "[view][dash]") {
  const auto swing = view::swing_time(plot_of(shape(GENERATE(0, 1, 2, 3))));
  constexpr view::DashScale plot = logical(1280.0);
  const auto shown = [&](std::int64_t ms) {
    return view::dashes_show(swing, core::Time::duration{ms}, plot);
  };
  // Zooming out turns the line solid once: every shorter window has dashes.
  constexpr std::int64_t longest = std::int64_t{20} * 365 * 86'400'000;
  const auto windows = std::views::iota(std::int64_t{1}, longest);
  const std::int64_t solid = *std::ranges::partition_point(windows, shown);
  REQUIRE(solid > 1);
  REQUIRE(solid < longest - 1);
  for (std::int64_t ms = 1; ms < longest / 7; ms *= 7) {
    CAPTURE(ms);
    CHECK(shown(ms) == (ms < solid));
  }
  // The unit of the plot's lengths does not matter, only their ratio to the
  // window: at the very limit, but for a millisecond of rounding.
  for (const double k : {0.5, 3.125, 7.0}) {
    CAPTURE(k);
    const view::DashScale scaled{.width_px = k * plot.width_px,
                                 .min_swing_px = k * plot.min_swing_px};
    const view::DashScale wider{.width_px = k * plot.width_px,
                                .min_swing_px = plot.min_swing_px};
    for (const std::int64_t ms : {solid - 2, solid + 1}) {
      CHECK(view::dashes_show(swing, core::Time::duration{ms}, scaled) ==
            shown(ms));
      const auto k_ms = static_cast<std::int64_t>(static_cast<double>(ms) * k);
      CHECK(view::dashes_show(swing, core::Time::duration{k_ms}, wider) ==
            shown(ms));
    }
  }
}
