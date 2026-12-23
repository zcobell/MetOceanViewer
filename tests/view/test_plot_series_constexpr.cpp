// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// nearest's kernel, detail::nearest_time (mov/view/plot_series.hpp;
// docs/chart-design.md §5.7), at compile time: the tolerance, the tie rule
// and the ends. PlotSeries itself is in test_plot_series.cpp (TimeSeries is
// built at run time).

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

#include "mov/core/time.hpp"
#include "mov/view/plot_series.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;

constexpr core::Time at(std::int64_t minutes) {
  return core::Time{std::chrono::minutes{minutes}};
}

constexpr std::array<core::Time, 4> times{at(0), at(10), at(20), at(60)};

constexpr std::optional<std::size_t> near(std::int64_t minutes,
                                          core::Time::duration tolerance) {
  return view::detail::nearest_time(times, at(minutes), tolerance);
}

}  // namespace

TEST_CASE("nearest at compile time", "[view][plot_series][nearest]") {
  STATIC_REQUIRE(near(4, 5min) == 0);
  STATIC_REQUIRE(near(6, 5min) == 1);
  STATIC_REQUIRE(near(5, 5min) == 0);  // a tie: the earlier sample
  STATIC_REQUIRE(near(15, 5min) == 1);
  STATIC_REQUIRE(near(40, 20min) == 2);
  STATIC_REQUIRE(not near(40, 19min));
  STATIC_REQUIRE(near(20, 0min) == 2);
  STATIC_REQUIRE(not near(20, -1ms));
  STATIC_REQUIRE(near(-60, 60min) == 0);
  STATIC_REQUIRE(not near(-61, 60min));
  STATIC_REQUIRE(near(120, 60min) == 3);
  STATIC_REQUIRE(
      not view::detail::nearest_time(std::span<const core::Time>{}, at(0), 1h));
  constexpr std::array<core::Time, 1> one{at(0)};
  STATIC_REQUIRE(view::detail::nearest_time(one, at(0), 0ms) == 0);
  STATIC_REQUIRE(
      view::detail::nearest_time(one, at(0), core::Time::duration::max()) == 0);
}

TEST_CASE("nearest does not overflow between far times",
          "[view][plot_series][nearest]") {
  using Ms = std::chrono::milliseconds;
  constexpr std::array<core::Time, 2> far{
      core::Time{Ms{std::numeric_limits<std::int64_t>::min()}},
      core::Time{Ms{std::numeric_limits<std::int64_t>::max()}}};
  constexpr auto max = core::Time::duration::max();
  STATIC_REQUIRE(view::detail::nearest_time(far, core::Time{Ms{0}}, max) == 1);
  STATIC_REQUIRE(view::detail::nearest_time(far, core::Time{Ms{-1}}, max) == 0);
  STATIC_REQUIRE(
      not view::detail::nearest_time(far, core::Time{Ms{-1}}, max - 1ms));
}
