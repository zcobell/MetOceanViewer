// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The keyboard's steps of the crosshair (mov/view/cursor_steps.hpp;
// docs/chart-design.md section 5.7).

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <limits>
#include <vector>

#include "mov/core/time.hpp"
#include "mov/view/cursor_steps.hpp"

namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;

namespace {

constexpr core::Time t0{
    std::chrono::sys_days{std::chrono::year{2026} / 10 / 1}};
// Hourly, then a gap of a day.
const std::vector<core::Time> times{t0, t0 + 1h, t0 + 2h, t0 + 26h, t0 + 27h};

}  // namespace

TEST_CASE("step_samples walks the samples and stops at the ends",
          "[view][chart]") {
  CHECK(view::step_samples(times, t0 + 1h, 1) == t0 + 2h);
  CHECK(view::step_samples(times, t0 + 1h, -1) == t0);
  CHECK(view::step_samples(times, t0 + 2h, 1) == t0 + 26h);
  CHECK(view::step_samples(times, t0, 2) == t0 + 2h);
  CHECK(view::step_samples(times, t0 + 27h, 1) == t0 + 27h);
  CHECK(view::step_samples(times, t0, -1) == t0);
  CHECK(view::step_samples(times, t0, std::numeric_limits<int>::max()) ==
        t0 + 27h);
  CHECK(view::step_samples(times, t0 + 27h, std::numeric_limits<int>::min()) ==
        t0);
  CHECK(view::step_samples(times, t0 + 50min, 0) == t0 + 1h);
  CHECK_FALSE(view::step_samples({}, t0, 1));
}

TEST_CASE("step_samples from between two samples goes to the next one",
          "[view][chart]") {
  CHECK(view::step_samples(times, t0 + 90min, 1) == t0 + 2h);
  CHECK(view::step_samples(times, t0 + 90min, -1) == t0 + 1h);
  CHECK(view::step_samples(times, t0 - 5h, 1) == t0);
  CHECK(view::step_samples(times, t0 + 100h, -1) == t0 + 27h);
}

TEST_CASE("step_duration lands on a sample and always moves", "[view][chart]") {
  CHECK(view::step_duration(times, t0, 2h) == t0 + 2h);
  // Shorter than the series' own step: one sample on.
  CHECK(view::step_duration(times, t0, 5min) == t0 + 1h);
  CHECK(view::step_duration(times, t0 + 2h, 1h) == t0 + 26h);
  CHECK(view::step_duration(times, t0 + 26h, -1h) == t0 + 2h);
  CHECK(view::step_duration(times, t0 + 27h, -3h) == t0 + 26h);
  // The ends, and no overflow on the way there.
  CHECK(view::step_duration(times, t0 + 27h, 1h) == t0 + 27h);
  CHECK(view::step_duration(times, t0, core::Time::duration::max()) ==
        t0 + 27h);
  CHECK(view::step_duration(times, t0, core::Time::duration::min()) == t0);
  CHECK(view::step_duration(times, t0 + 40min, 0ms) == t0 + 1h);
  CHECK_FALSE(view::step_duration({}, t0, 1h));
}

TEST_CASE("nearest_sample reaches a sample however far", "[view][chart]") {
  const std::vector<core::Time> far{core::Time::min(), core::Time::max()};
  CHECK(view::nearest_sample(std::vector{core::Time::max()},
                             core::Time::min()) == core::Time::max());
  CHECK(view::nearest_sample(std::vector{core::Time::min()},
                             core::Time::max()) == core::Time::min());
  CHECK(view::nearest_sample(far, core::Time{1ms}) == core::Time::max());
}
