// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The steps between times and their median (mov/view/time_steps.hpp): the
// one median step of PlotSeries::step() and DisplayedSeries::interval,
// total and saturating. The compile-time cases of step_between are in
// test_time_steps_constexpr.cpp.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

#include "mov/core/time.hpp"
#include "mov/view/time_steps.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;
using Duration = core::Time::duration;
using Ms = std::chrono::milliseconds;

core::Time at(std::int64_t ms) { return core::Time{Ms{ms}}; }

const core::Time lowest = at(std::numeric_limits<std::int64_t>::min());
const core::Time highest = at(std::numeric_limits<std::int64_t>::max());

}  // namespace

TEST_CASE("steps_of takes the steps between successive times",
          "[view][time_steps]") {
  CHECK(view::steps_of({}).empty());
  const std::vector<core::Time> one{at(5)};
  CHECK(view::steps_of(one).empty());
  const std::vector<core::Time> three{at(0), at(5), at(7)};
  CHECK(view::steps_of(three) == std::vector<Duration>{5ms, 2ms});
  // Steps past int64 saturate.
  const std::vector<core::Time> far{lowest, at(0), highest};
  CHECK(view::steps_of(far) ==
        std::vector<Duration>{Duration::max(), Duration::max()});
}

TEST_CASE("median_step is the upper middle step, total", "[view][time_steps]") {
  CHECK_FALSE(view::median_step({}));
  const std::vector<core::Time> one{at(0)};
  CHECK_FALSE(view::median_step(one));
  const std::vector<core::Time> two{at(0), at(10)};
  CHECK(view::median_step(two) == 10ms);
  // Steps 1, 2, 3, 4: the upper middle of four is the third smallest.
  const std::vector<core::Time> even{at(0), at(4), at(5), at(7), at(10)};
  CHECK(view::median_step(even) == 3ms);
  // Steps 5, 1, 9: the middle of three.
  const std::vector<core::Time> odd{at(0), at(5), at(6), at(15)};
  CHECK(view::median_step(odd) == 5ms);
  const std::vector<core::Time> far{lowest, highest};
  CHECK(view::median_step(far) == Duration::max());
}

TEST_CASE("upper_median selects in place", "[view][time_steps]") {
  std::vector<Duration> none;
  CHECK_FALSE(view::upper_median(none));
  std::vector<Duration> steps{4ms, 1ms, 3ms, 2ms};
  CHECK(view::upper_median(steps) == 3ms);
  // Reordered, but the same steps.
  std::ranges::sort(steps);
  CHECK(steps == std::vector<Duration>{1ms, 2ms, 3ms, 4ms});
}
