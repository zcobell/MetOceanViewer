// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Where the time axis' labels stand (docs/chart-design.md section 7.1).

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <random>
#include <vector>

#include "mov/view/tick_label_places.hpp"

namespace view = mov::view;

namespace {

using Places = std::vector<std::optional<double>>;

view::AxisLabelBox time_at(double center, double width = 30.0) {
  return {.center_px = center,
          .width_px = width,
          .rank = view::AxisLabelRank::time};
}
view::AxisLabelBox date_at(double center, double width = 40.0) {
  return {.center_px = center,
          .width_px = width,
          .rank = view::AxisLabelRank::date};
}
view::AxisLabelBox now_at(double center, double width = 24.0) {
  return {
      .center_px = center, .width_px = width, .rank = view::AxisLabelRank::now};
}

Places places(const std::vector<view::AxisLabelBox>& labels,
              double plot = 400.0, double gap = 8.0) {
  return view::place_tick_labels(labels, plot, gap);
}

}  // namespace

TEST_CASE("a time label stands under its tick", "[view][tick_labels]") {
  CHECK(places({}).empty());
  CHECK(places({date_at(100), time_at(200), time_at(300)}) ==
        Places{100.0, 200.0, 300.0});
}

TEST_CASE("a time label that would leave the plot moves inside it",
          "[view][tick_labels]") {
  CHECK(places({date_at(0), time_at(200), time_at(400)}) ==
        Places{20.0, 200.0, 385.0});
  CHECK(places({date_at(12), date_at(395)}) == Places{20.0, 380.0});
  // Just as wide as the plot.
  CHECK(places({date_at(0)}, 40.0) == Places{20.0});
}

TEST_CASE("a date stays before a time of day", "[view][tick_labels]") {
  // The date moves to 20 and ends at 40; the hour begins at 41.
  CHECK(places({date_at(0), time_at(56), time_at(112)}) ==
        Places{20.0, std::nullopt, 112.0});
  CHECK(places({time_at(288), time_at(344), date_at(400)}) ==
        Places{288.0, std::nullopt, 380.0});
}

TEST_CASE("a label under its tick stays before a moved one of its kind",
          "[view][tick_labels]") {
  CHECK(places({time_at(0), time_at(50), time_at(112)}) ==
        Places{std::nullopt, 50.0, 112.0});
  CHECK(places({date_at(300), date_at(355), date_at(400)}) ==
        Places{300.0, 355.0, std::nullopt});
}

TEST_CASE("of two moved labels that touch one stays", "[view][tick_labels]") {
  // On a plot for one label only.
  CHECK(places({time_at(0), time_at(50)}, 50.0) == Places{15.0, std::nullopt});
  CHECK(places({time_at(0), date_at(50)}, 50.0) == Places{std::nullopt, 30.0});
}

TEST_CASE("Now takes the place of any label it would touch",
          "[view][tick_labels]") {
  // A date under its tick, and one that had moved.
  CHECK(places({date_at(100), time_at(200), date_at(300), now_at(120)}) ==
        Places{std::nullopt, 200.0, 300.0, 120.0});
  CHECK(places({date_at(100), time_at(200), now_at(230)}) ==
        Places{100.0, std::nullopt, 230.0});
  // Two of them, when it stands between.
  CHECK(places({time_at(100), time_at(140), now_at(120)}) ==
        Places{std::nullopt, std::nullopt, 120.0});
  // One that touches neither leaves both.
  CHECK(places({time_at(100), time_at(180), now_at(140)}) ==
        Places{100.0, 180.0, 140.0});
  // It moves inside the plot too, and stays there before a label under its
  // tick.
  CHECK(places({date_at(12), time_at(380), now_at(398)}) ==
        Places{20.0, std::nullopt, 388.0});
}

TEST_CASE("a label without a place in the plot is left out",
          "[view][tick_labels]") {
  constexpr double nan = std::numeric_limits<double>::quiet_NaN();
  constexpr double infinity = std::numeric_limits<double>::infinity();
  CHECK(places({date_at(10)}, 39.0) == Places{std::nullopt});
  CHECK(places({date_at(10)}, 0.0) == Places{std::nullopt});
  CHECK(places({date_at(10)}, nan) == Places{std::nullopt});
  CHECK(places({date_at(nan), time_at(100)}) == Places{std::nullopt, 100.0});
  CHECK(places({date_at(50, nan), time_at(100, infinity)}) ==
        Places{std::nullopt, std::nullopt});
}

TEST_CASE("placed labels keep their gap and leave none out needlessly",
          "[view][tick_labels]") {
  std::seed_seq seed{2026, 12, 24};
  std::mt19937_64 random{seed};
  std::uniform_real_distribution<double> step{20.0, 90.0};
  std::uniform_real_distribution<double> width{15.0, 80.0};
  std::uniform_real_distribution<double> first{0.0, 30.0};
  std::bernoulli_distribution is_date{0.3};
  std::bernoulli_distribution has_now{0.5};
  std::uniform_real_distribution<double> anywhere{0.0, 440.0};
  constexpr double plot = 440.0;
  constexpr double gap = 8.0;
  for (int run = 0; run < 1000; ++run) {
    std::vector<view::AxisLabelBox> labels;
    const double apart = step(random);
    double x = first(random);
    while (x <= plot) {
      labels.push_back({.center_px = x,
                        .width_px = width(random),
                        .rank = is_date(random) ? view::AxisLabelRank::date
                                                : view::AxisLabelRank::time});
      x += apart;
    }
    if (has_now(random)) {
      labels.push_back(now_at(anywhere(random)));
    }
    const Places at = places(labels, plot, gap);
    REQUIRE(at.size() == labels.size());
    const auto touch = [&](std::size_t i, std::size_t j, double a, double b) {
      return std::abs(a - b) <
             ((labels[i].width_px + labels[j].width_px) / 2.0) + gap;
    };
    for (std::size_t i = 0; i < at.size(); ++i) {
      CAPTURE(run, i, apart);
      const double half = labels[i].width_px / 2.0;
      if (const auto here = at[i]) {
        CHECK(*here - half >= 0.0);
        CHECK(*here + half <= plot);
        for (std::size_t j = i + 1; j < at.size(); ++j) {
          CHECK((not at[j] or not touch(i, j, *here, at[j].value_or(0.0))));
        }
        continue;
      }
      // Left out: one that stays is in its way, and that one is of no later
      // kind.
      const double wanted =
          std::fmin(std::fmax(labels[i].center_px, half), plot - half);
      bool in_the_way = false;
      for (std::size_t j = 0; j < at.size(); ++j) {
        in_the_way = in_the_way or
                     (at[j] and touch(i, j, wanted, at[j].value_or(0.0)) and
                      labels[j].rank <= labels[i].rank);
      }
      CHECK(in_the_way);
    }
  }
}
