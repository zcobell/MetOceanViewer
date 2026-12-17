// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The frame watchdog (mov/view/frosting.hpp): watchdog_trips over its
// window, judged_frames. renders_on_gpu and frosting_enabled are in
// test_frosting.cpp: RendererFacts holds a std::string, and libc++ 18 does
// not make such a variant a literal type.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include "mov/view/frosting.hpp"

namespace view = mov::view;

namespace {

using std::chrono::milliseconds;
using std::chrono::nanoseconds;
using view::FrameSample;
using FrameTime = view::FrameClock::time_point;

/// `count` frames `interval` apart from `start`, each costing `cost`.
constexpr void frames(std::vector<FrameSample>& out, int count,
                      milliseconds interval, milliseconds cost,
                      milliseconds start) {
  for (int i = 0; i < count; ++i) {
    out.push_back({.began = FrameTime{start + (i * interval)}, .cost = cost});
  }
}

constexpr bool trips(int count, milliseconds interval, milliseconds cost) {
  std::vector<FrameSample> s;
  frames(s, count, interval, cost, milliseconds{0});
  return view::watchdog_trips(s);
}

}  // namespace

TEST_CASE("the watchdog trips on a slow renderer", "[view][frosting]") {
  // 30 fps at 30 ms a frame for 2.5 s.
  STATIC_REQUIRE(trips(76, milliseconds{33}, milliseconds{30}));
  // Not before 2 s of movement.
  STATIC_REQUIRE(not trips(60, milliseconds{33}, milliseconds{30}));
  STATIC_REQUIRE(not view::watchdog_trips({}));
  STATIC_REQUIRE(not trips(1, milliseconds{33}, milliseconds{300}));
  // Exactly the budget is within it.
  STATIC_REQUIRE(not trips(120, milliseconds{20}, milliseconds{25}));
  STATIC_REQUIRE(trips(120, milliseconds{20}, milliseconds{26}));
}

TEST_CASE("a slow drag on a fast GPU does not trip the watchdog",
          "[view][frosting]") {
  // Frames far apart (the map moves rarely), each cheap: 3 s at 12 fps.
  STATIC_REQUIRE(not trips(37, milliseconds{83}, milliseconds{4}));
}

TEST_CASE("GUI stalls that bunch frames do not trip the watchdog",
          "[view][frosting]") {
  // Bursts of three frames 2 ms apart, every 90 ms, each cheap.
  STATIC_REQUIRE(not[] {
    std::vector<FrameSample> s;
    for (int burst = 0; burst < 40; ++burst) {
      frames(s, 3, milliseconds{2}, milliseconds{3}, milliseconds{burst * 90});
    }
    return view::watchdog_trips(s);
  }());
}

TEST_CASE("the watchdog judges the latest 2 s of movement",
          "[view][frosting]") {
  // Idle gaps add no movement: 1 s, a 5 s pause, then 0.9 s, all costly.
  STATIC_REQUIRE(not[] {
    std::vector<FrameSample> s;
    frames(s, 51, milliseconds{20}, milliseconds{40}, milliseconds{0});
    frames(s, 46, milliseconds{20}, milliseconds{40}, milliseconds{6000});
    return view::watchdog_trips(s);
  }());
  // 1.2 s after the pause reaches the window.
  STATIC_REQUIRE([] {
    std::vector<FrameSample> s;
    frames(s, 51, milliseconds{20}, milliseconds{40}, milliseconds{0});
    frames(s, 61, milliseconds{20}, milliseconds{40}, milliseconds{6000});
    return view::watchdog_trips(s);
  }());
  // Costly frames older than the latest 2 s do not count.
  STATIC_REQUIRE(not[] {
    std::vector<FrameSample> s;
    frames(s, 150, milliseconds{20}, milliseconds{40}, milliseconds{0});
    frames(s, 120, milliseconds{20}, milliseconds{5}, milliseconds{3000});
    return view::watchdog_trips(s);
  }());
  // A clock that went back adds no movement: 0.98 s twice.
  STATIC_REQUIRE(not[] {
    std::vector<FrameSample> s;
    frames(s, 50, milliseconds{20}, milliseconds{40}, milliseconds{5000});
    frames(s, 50, milliseconds{20}, milliseconds{40}, milliseconds{0});
    return view::watchdog_trips(s);
  }());
}

TEST_CASE("the watchdog trips when more than half the window is costly",
          "[view][frosting]") {
  constexpr auto alternating = [](int costly_every) {
    std::vector<FrameSample> s;
    s.reserve(101);
    for (int i = 0; i < 101; ++i) {
      s.push_back(
          {.began = FrameTime{milliseconds{20} * i},
           .cost = i % costly_every == 0 ? milliseconds{40} : milliseconds{5}});
    }
    return view::watchdog_trips(s);
  };
  // 101 frames, 2 s: 51 costly of 101 trips, 34 of 101 does not.
  STATIC_REQUIRE(alternating(2));
  STATIC_REQUIRE(not alternating(3));
  // A window of an even count (102 frames, 2 s of movement around an idle
  // gap): half costly is not more than half, one more is.
  constexpr auto around_gap = [](int costly) {
    std::vector<FrameSample> s;
    frames(s, 51, milliseconds{20}, milliseconds{5}, milliseconds{0});
    frames(s, 51, milliseconds{20}, milliseconds{5}, milliseconds{1500});
    for (int i = 0; i < costly; ++i) {
      s[static_cast<std::size_t>(i)].cost = milliseconds{40};
    }
    return view::watchdog_trips(s);
  };
  STATIC_REQUIRE(not around_gap(51));
  STATIC_REQUIRE(around_gap(52));
}

TEST_CASE("judged_frames is the latest 2 s of movement", "[view][frosting]") {
  // 120 frames 20 ms apart: the window is the latest 101 (100 steps, 2 s).
  STATIC_REQUIRE([] {
    std::vector<FrameSample> s;
    frames(s, 120, milliseconds{20}, milliseconds{5}, milliseconds{0});
    const auto window = view::judged_frames(s);
    return window.size() == 101 and window.data() == s.data() + 19;
  }());
  STATIC_REQUIRE(view::judged_frames({}).empty());
  // Dropping the samples before the window changes no later answer.
  STATIC_REQUIRE([] {
    std::vector<FrameSample> s;
    frames(s, 120, milliseconds{20}, milliseconds{5}, milliseconds{0});
    const auto window = view::judged_frames(s);
    std::vector<FrameSample> kept(window.begin(), window.end());
    // Two calls, not a loop over {&s, &kept}: that loop is an internal
    // compiler error in MSVC 19.44 at compile time.
    frames(s, 60, milliseconds{20}, milliseconds{40}, milliseconds{2400});
    frames(kept, 60, milliseconds{20}, milliseconds{40}, milliseconds{2400});
    return view::watchdog_trips(s) == view::watchdog_trips(kept) and
           std::ranges::equal(view::judged_frames(s),
                              view::judged_frames(kept));
  }());
}

TEST_CASE("watchdog_trips is total over any frame times", "[view][frosting]") {
  using Limits = std::numeric_limits<std::int64_t>;
  constexpr auto at = [](std::int64_t ns) {
    return FrameSample{.began = FrameTime{nanoseconds{ns}},
                       .cost = milliseconds{40}};
  };
  // The extremes of the clock: their difference overflows int64, and
  // counts as an idle gap.
  constexpr std::array extremes{at(Limits::min()), at(Limits::max()),
                                at(Limits::min()), at(0), at(Limits::max())};
  STATIC_REQUIRE(not view::watchdog_trips(extremes));
  STATIC_REQUIRE(view::judged_frames(extremes).empty());
}
