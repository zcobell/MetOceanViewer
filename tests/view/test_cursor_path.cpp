// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Where the keyboard takes the crosshair (mov/view/cursor_path.hpp;
// docs/chart-design.md section 5.7).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <limits>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/view/cursor_path.hpp"
#include "mov/view/series_display.hpp"

namespace core = mov::core;
namespace view = mov::view;
using core::Dry;
using core::Missing;
using core::Sample;
using core::Time;
using namespace std::chrono_literals;

namespace {

constexpr Time t0{std::chrono::sys_days{std::chrono::year{2026} / 10 / 1}};

[[nodiscard]] view::ShownSeries series(core::TimeAxis times,
                                       std::vector<Sample> samples) {
  auto made = core::TimeSeries::make(
      std::move(times), std::move(samples),
      core::SeriesMeta::make({.quantity = core::Quantity::water_level,
                              .label = {},
                              .unit = core::LengthUnit::meter}));
  REQUIRE(made.has_value());
  return view::ShownSeries::make(*std::move(made), view::SeriesRole::other, 0);
}

/// A value at each of `times`.
[[nodiscard]] view::ShownSeries values_at(core::TimeAxis times) {
  std::vector<Sample> samples(times.size(), core::finite_or_missing(1.0));
  return series(std::move(times), std::move(samples));
}

[[nodiscard]] view::CursorPath along(
    const std::vector<const view::ShownSeries*>& series) {
  const auto always = core::TimeRange::make(Time::min(), Time::max());
  REQUIRE(always.has_value());
  return view::CursorPath::along(series, *always);
}

/// The stops one after another from `from`, itself left out.
[[nodiscard]] std::vector<Time> walk(const view::CursorPath& path, Time from,
                                     int by) {
  std::vector<Time> out;
  for (auto at = path.step(from, by); at and *at != from;
       at = path.step(from, by)) {
    out.push_back(*at);
    from = *at;
  }
  return out;
}

/// Hourly, then a gap of a day.
[[nodiscard]] view::ShownSeries hourly_and_a_gap() {
  return values_at({t0, t0 + 1h, t0 + 2h, t0 + 26h, t0 + 27h});
}

}  // namespace

TEST_CASE("a cursor path walks the samples and stops at the ends",
          "[view][chart]") {
  const auto s = hourly_and_a_gap();
  const auto path = along({&s});
  CHECK(path.step(t0 + 1h, 1) == t0 + 2h);
  CHECK(path.step(t0 + 1h, -1) == t0);
  CHECK(path.step(t0 + 2h, 1) == t0 + 26h);
  CHECK(path.step(t0, 2) == t0 + 2h);
  CHECK(path.step(t0 + 27h, 1) == t0 + 27h);
  CHECK(path.step(t0, -1) == t0);
  CHECK(path.step(t0, std::numeric_limits<int>::max()) == t0 + 27h);
  CHECK(path.step(t0 + 27h, std::numeric_limits<int>::min()) == t0);
  CHECK(path.step(t0 + 50min, 0) == t0 + 1h);
  // From between two samples, and from outside, to the next one that way.
  CHECK(path.step(t0 + 90min, 1) == t0 + 2h);
  CHECK(path.step(t0 + 90min, -1) == t0 + 1h);
  CHECK(path.step(t0 - 5h, 1) == t0);
  CHECK(path.step(t0 + 100h, -1) == t0 + 27h);
  // Nothing further that way: the end.
  CHECK(path.step(t0 + 100h, 1) == t0 + 27h);
}

TEST_CASE("a cursor path without a sample has no stop", "[view][chart]") {
  const auto none = values_at({});
  for (const auto& path : {along({}), along({&none})}) {
    CHECK(path.empty());
    CHECK_FALSE(path.nearest(t0));
    CHECK_FALSE(path.step(t0, 1));
    CHECK_FALSE(path.step(t0, Time::duration{1h}));
  }
}

TEST_CASE("a step by a duration lands on a sample and always moves",
          "[view][chart]") {
  const auto s = hourly_and_a_gap();
  const auto path = along({&s});
  const auto by = [&path](Time from, Time::duration d) {
    return path.step(from, d);
  };
  CHECK(by(t0, 2h) == t0 + 2h);
  // Shorter than the series' own step: one sample on.
  CHECK(by(t0, 5min) == t0 + 1h);
  CHECK(by(t0 + 2h, 1h) == t0 + 26h);
  CHECK(by(t0 + 26h, -1h) == t0 + 2h);
  CHECK(by(t0 + 27h, -3h) == t0 + 26h);
  // The ends, and no overflow on the way there.
  CHECK(by(t0 + 27h, 1h) == t0 + 27h);
  CHECK(by(t0, Time::duration::max()) == t0 + 27h);
  CHECK(by(t0, Time::duration::min()) == t0);
  CHECK(by(t0 + 40min, 0ms) == t0 + 1h);
}

TEST_CASE("the nearest stop is found however far, the earlier on a tie",
          "[view][chart]") {
  const auto s = hourly_and_a_gap();
  const auto path = along({&s});
  CHECK(path.nearest(t0 + 30min) == t0);
  CHECK(path.nearest(t0 + 31min) == t0 + 1h);
  CHECK(path.nearest(Time::min()) == t0);
  CHECK(path.nearest(Time::max()) == t0 + 27h);
  const auto far = values_at({Time::min(), Time::max() - 1ms});
  CHECK(along({&far}).nearest(Time{1ms}) == Time::max() - 1ms);
}

TEST_CASE("Missing rows that the line runs across are no stops",
          "[view][chart]") {
  // Waves every 30 minutes in 10-minute rows; the report at 90 is lost.
  core::TimeAxis times;
  std::vector<Sample> samples;
  for (int row = 0; row <= 36; ++row) {
    times.push_back(t0 + (row * 10min));
    samples.push_back(row % 3 == 0 and row != 9 ? core::finite_or_missing(2.0)
                                                : Sample{Missing{}});
  }
  const auto waves = series(std::move(times), std::move(samples));
  const auto path = along({&waves});
  std::vector<Time> stops{t0, t0 + 30min, t0 + 60min,
                          // The broken line: every lost row tells of it.
                          t0 + 70min, t0 + 80min, t0 + 90min, t0 + 100min,
                          t0 + 110min};
  for (const auto after : std::views::iota(4, 13)) {
    stops.push_back(t0 + (after * 30min));
  }
  CHECK(walk(path, t0 - 1min, 1) == stops);
  std::vector<Time> back = stops;
  std::ranges::reverse(back);
  CHECK(walk(path, t0 + 361min, -1) == back);
  CHECK(path.nearest(t0 + 10min) == t0);
  CHECK(path.nearest(t0 + 20min) == t0 + 30min);
  CHECK(path.nearest(t0 + 79min) == t0 + 80min);
}

TEST_CASE("Dry samples and a gauge that was out are stops", "[view][chart]") {
  const auto flat = series(
      {t0, t0 + 1h, t0 + 2h},
      {core::finite_or_missing(1.0), Dry{}, core::finite_or_missing(1.0)});
  CHECK(along({&flat}).step(t0, 1) == t0 + 1h);
  const auto out =
      series({t0, t0 + 1h, t0 + 2h}, {Missing{}, Missing{}, Missing{}});
  CHECK(walk(along({&out}), t0, 1) == std::vector{t0 + 1h, t0 + 2h});
}

TEST_CASE("the nearest stop is a stop from anywhere", "[view][chart]") {
  // Every kind of end and middle: a gauge out at both ends, a gap in the
  // line, a flat that fell dry, and rows that the line runs across, some of
  // them the first after another series' end.
  const auto gauge = series(
      {t0 + 2h, t0 + 3h, t0 + 4h, t0 + 5h, t0 + 9h, t0 + 10h},
      {Missing{}, core::finite_or_missing(1.0), Dry{},
       core::finite_or_missing(1.0), core::finite_or_missing(1.0), Missing{}});
  core::TimeAxis rows;
  std::vector<Sample> samples;
  for (int row = 0; row <= 90; ++row) {
    rows.push_back(t0 + (row * 10min));
    samples.push_back(row % 3 == 0 and row != 6 and row != 69
                          ? core::finite_or_missing(2.0)
                          : Sample{Missing{}});
  }
  const auto waves = series(std::move(rows), std::move(samples));
  for (const auto& path : {along({&gauge}), along({&waves}),
                           along({&gauge, &waves}), along({&waves, &gauge})}) {
    const std::vector<Time> stops = walk(path, Time::min(), 1);
    REQUIRE(stops.size() >= 6);
    Time wrong = Time::max();
    for (Time at = t0 - 1h; at <= t0 + 17h; at += 1min) {
      const auto by_hand = std::ranges::min_element(stops, {}, [at](Time stop) {
        return stop < at ? at - stop : stop - at;
      });
      if (path.nearest(at) != *by_hand) {
        wrong = std::min(wrong, at);
      }
    }
    CHECK(wrong == Time::max());
  }
}

TEST_CASE("past a series' ends the path goes on along the others, and back",
          "[view][chart]") {
  const auto observed = values_at({t0 + 2h, t0 + 3h, t0 + 4h});
  // On the half hours, from before the observations to after them.
  const auto predicted = values_at({t0 + 30min, t0 + 90min, t0 + 150min,
                                    t0 + 210min, t0 + 270min, t0 + 330min});
  const auto model = values_at({t0 + 5h, t0 + 6h, t0 + 7h});
  const auto path = along({&observed, &observed, &predicted, &model});
  const std::vector<Time> stops{t0 + 30min,  t0 + 90min, t0 + 2h,
                                t0 + 3h,     t0 + 4h,    t0 + 270min,
                                t0 + 330min, t0 + 6h,    t0 + 7h};
  CHECK(walk(path, t0, 1) == stops);
  std::vector<Time> back = stops;
  std::ranges::reverse(back);
  CHECK(walk(path, t0 + 8h, -1) == back);
  // Between two legs: the nearer end.
  CHECK(path.nearest(t0 + 4h + 14min) == t0 + 4h);
  CHECK(path.nearest(t0 + 4h + 16min) == t0 + 270min);
  CHECK(path.step(t0 + 4h, Time::duration{2h}) == t0 + 6h);
  // The first series without a sample: the next one leads.
  const auto none = values_at({});
  CHECK(walk(along({&none, &model}), t0, 1) ==
        std::vector{t0 + 5h, t0 + 6h, t0 + 7h});
}

TEST_CASE("a cursor path stays inside the chart's span", "[view][chart]") {
  const auto s = hourly_and_a_gap();
  const auto other = values_at({t0 - 3h, t0 + 90min, t0 + 25h, t0 + 40h});
  const std::vector<const view::ShownSeries*> both{&s, &other};
  const auto within = [&both](Time begin, Time end) {
    const auto range = core::TimeRange::make(begin, end);
    REQUIRE(range.has_value());
    return view::CursorPath::along(both, *range);
  };
  // The end is no part of a range.
  const auto path = within(t0 + 1h, t0 + 27h);
  CHECK(walk(path, t0 + 1h, 1) == std::vector{t0 + 2h, t0 + 26h});
  CHECK(path.step(t0 + 1h, -1) == t0 + 1h);
  CHECK(path.step(t0 + 2h, Time::duration{24h * 365}) == t0 + 26h);
  // Past the first one's stops there the other's, and none outside.
  CHECK(walk(within(t0 + 80min, t0 + 25h + 30min), t0 + 80min, 1) ==
        std::vector{t0 + 90min, t0 + 2h, t0 + 25h});
  CHECK(within(t0 + 3h, t0 + 4h).empty());
}
