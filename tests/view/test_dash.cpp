// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/plot_series.hpp"
#include "mov/view/viewport.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;
using Catch::Approx;

constexpr core::Time t0{std::chrono::sys_days{std::chrono::year{2025} / 1 / 1}};

/// Values `step` apart from t0; Missing for a value that is not finite.
view::PlotSeries plot_of(const std::vector<double>& values,
                         core::Time::duration step = 1h) {
  auto series = core::TimeSeries::make(
      core::to_vector(std::views::iota(std::size_t{0}, values.size()) |
                      std::views::transform([step](std::size_t i) {
                        return t0 + (static_cast<std::int64_t>(i) * step);
                      })),
      core::to_vector(values | std::views::transform(core::finite_or_missing)),
      core::SeriesMeta{});
  REQUIRE(series.has_value());
  return view::PlotSeries::make(*series);
}

/// `days` of hourly tides of two constituents, 12.42 and 12 h apart: springs
/// and neaps.
view::PlotSeries tides(std::size_t days) {
  return plot_of(core::to_vector(
      std::views::iota(std::size_t{0}, days * 24) |
      std::views::transform([](std::size_t hour) {
        const double t = 2.0 * std::numbers::pi * static_cast<double>(hour);
        return std::sin(t / 12.42) + (0.4 * std::sin(t / 12.0));
      })));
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
  // Neither the unit nor the datum matters.
  CHECK(hours(view::swing_time(plot_of({-70, 30, -70}))) == Approx(1.0));
  // Between values: a Missing sample is none.
  CHECK(hours(view::swing_time(plot_of(
            {0, std::numeric_limits<double>::quiet_NaN(), 1}))) == Approx(2.0));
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
  const auto swing = view::swing_time(tides(365));
  // Springs swing over the whole range and neaps over less than half of it.
  CHECK(hours(swing) > 6.2);
  CHECK(hours(swing) < 12.4);

  constexpr double card = 441.0;
  constexpr double expanded = 1280.0;
  CHECK(view::dashes_show(swing, 24h * 5, {.width_px = card}));
  CHECK(view::dashes_show(swing, 24h * 30, {.width_px = expanded}));
  CHECK_FALSE(view::dashes_show(swing, 24h * 30, {.width_px = card}));
  CHECK_FALSE(view::dashes_show(swing, 24h * 365, {.width_px = card}));
  CHECK_FALSE(view::dashes_show(swing, 24h * 365, {.width_px = expanded}));
}

TEST_CASE("A pan never changes whether the dashes show", "[view][dash]") {
  const view::PlotSeries year = tides(365);
  const auto swing = view::swing_time(year);
  const auto span =
      core::TimeRange::make(year.times().front(), year.times().back() + 1ms);
  REQUIRE(span.has_value());
  const view::Viewport all = view::Viewport::make(*span, 1h);
  constexpr double width = 1280.0;

  // The widest window with dashes, to the millisecond, and one more: where a
  // rule that asked what the window shows would change its mind.
  core::Time::duration dashed = 24h;
  core::Time::duration solid = 24h * 365;
  REQUIRE(view::dashes_show(swing, dashed, {.width_px = width}));
  REQUIRE_FALSE(view::dashes_show(swing, solid, {.width_px = width}));
  while (solid - dashed > 1ms) {
    const auto middle = dashed + ((solid - dashed) / 2);
    (view::dashes_show(swing, middle, {.width_px = width}) ? dashed : solid) =
        middle;
  }
  for (const core::Time::duration window : {dashed, solid}) {
    const double factor =
        static_cast<double>(window.count()) /
        static_cast<double>((span->end() - span->begin()).count());
    view::Viewport at = all.zoomed(span->begin(), factor);
    const auto width_of = [](const view::Viewport& v) {
      return v.window().end() - v.window().begin();
    };
    const core::Time::duration zoomed = width_of(at);
    const bool shown = view::dashes_show(swing, zoomed, {.width_px = width});
    // Whole columns, parts of one, and on past the end of the series.
    for (int step = 0; step < 500; ++step) {
      at = at.panned(step % 2 == 0 ? 7h : 11min);
      REQUIRE(width_of(at) == zoomed);
      REQUIRE(view::dashes_show(swing, width_of(at), {.width_px = width}) ==
              shown);
    }
  }
}
