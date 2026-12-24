// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// PlotSeries (mov/view/plot_series.hpp; docs/chart-design.md §5.1, K2):
// packing, the per-series step, the local gap rule and the runs with their
// gap tree, on hand-made series and against a brute-force oracle on seeded
// random ones; and nearest (§5.7) at run time. nearest's compile-time cases
// are in test_plot_series_constexpr.cpp, the steps' in test_time_steps*.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#include <optional>
#include <random>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/test/fixture.hpp"
#include "mov/view/min_max_index.hpp"
#include "mov/view/plot_series.hpp"
#include "view_test_support.hpp"

namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;
using Duration = core::Time::duration;
using view::RunIndex;

static_assert(std::forward_iterator<view::Runs::Iterator>);
static_assert(std::ranges::forward_range<const view::Runs>);

namespace {

const core::Time t0{std::chrono::sys_days{std::chrono::year{2026} / 9 / 1}};

const core::Sample missing{core::Missing{}};
const core::Sample dry{core::Dry{}};

core::Sample val(double v) {
  const auto s = core::Sample::of(v);
  REQUIRE(s.has_value());
  return s.value_or(missing);
}

core::TimeSeries series(core::TimeAxis times,
                        std::vector<core::Sample> samples) {
  auto made = core::TimeSeries::make(std::move(times), std::move(samples),
                                     core::SeriesMeta{});
  REQUIRE(made.has_value());
  return *std::move(made);
}

/// Samples at t0 + offsets, the i-th valued i.
core::TimeSeries at_offsets(const std::vector<Duration>& offsets) {
  core::TimeAxis times;
  std::vector<core::Sample> samples;
  for (std::size_t i = 0; i < offsets.size(); ++i) {
    times.push_back(t0 + offsets[i]);
    samples.push_back(val(static_cast<double>(i)));
  }
  return series(std::move(times), std::move(samples));
}

/// The given samples every `step` from t0.
core::TimeSeries every(Duration step, std::vector<core::Sample> samples) {
  core::TimeAxis times;
  for (std::size_t i = 0; i < samples.size(); ++i) {
    times.push_back(t0 + (step * static_cast<std::int64_t>(i)));
  }
  return series(std::move(times), std::move(samples));
}

/// The running sum, from zero, of `counts[k]` steps of `steps[k]`, one
/// segment after another: the offsets of a series with those cadences.
std::vector<Duration> cadence(const std::vector<Duration>& steps,
                              const std::vector<std::size_t>& counts) {
  std::vector<Duration> offsets{Duration::zero()};
  for (std::size_t k = 0; k < steps.size(); ++k) {
    for (std::size_t i = 0; i < counts[k]; ++i) {
      offsets.push_back(offsets.back() + steps[k]);
    }
  }
  return offsets;
}

using Span = std::pair<std::size_t, std::size_t>;

std::vector<Span> runs_of(const view::PlotSeries& p) {
  std::vector<Span> out;
  for (const core::Window w : p.runs()) {
    out.emplace_back(w.lo, w.hi);
  }
  return out;
}

std::vector<Duration> gaps_of(const view::PlotSeries& p) {
  return {p.runs().gaps().begin(), p.runs().gaps().end()};
}

std::size_t run_count(const core::TimeSeries& s) {
  const view::PlotSeries p = view::PlotSeries::make(s);
  return p.runs().size();
}

RunIndex run(std::size_t j) { return RunIndex{j}; }

// ---- The oracle: the gap rule written out plainly ---------------------------

/// The lower-middle median of `steps` by sorting (element (count - 1) / 2:
/// the 1st of 2, the 4th of 8); nullopt when empty.
std::optional<std::int64_t> lower_sorted_median(
    std::vector<std::int64_t> steps) {
  if (steps.empty()) {
    return std::nullopt;
  }
  std::ranges::sort(steps);
  return steps[(steps.size() - 1) / 2];
}

/// The upper-middle median by sorting (element count / 2), as step() takes.
std::optional<std::int64_t> upper_sorted_median(
    std::vector<std::int64_t> steps) {
  if (steps.empty()) {
    return std::nullopt;
  }
  std::ranges::sort(steps);
  return steps[steps.size() / 2];
}

/// What PlotSeries::make should hold for `s` (times within +-2^62 ms, so
/// no step saturates).
struct Expected {
  std::vector<core::Time> times;
  std::vector<double> values;
  std::vector<Span> runs;
  std::vector<Duration> gaps;
  std::optional<Duration> step;
};

/// The steps between successive times, in ms.
std::vector<std::int64_t> plain_steps(std::span<const core::Time> t) {
  std::vector<std::int64_t> steps;
  for (std::size_t k = 0; k + 1 < t.size(); ++k) {
    steps.push_back((t[k + 1] - t[k]).count());
  }
  return steps;
}

/// The local step at step k: the larger of the lower medians of the (up to)
/// 8 steps before it and the 8 after it; nullopt when there are none.
std::optional<std::int64_t> plain_local(const std::vector<std::int64_t>& steps,
                                        std::size_t k) {
  const auto slice = [&](std::size_t lo, std::size_t hi) {
    return std::vector<std::int64_t>(
        steps.begin() + static_cast<std::ptrdiff_t>(lo),
        steps.begin() + static_cast<std::ptrdiff_t>(hi));
  };
  // nullopt is less than any step.
  return std::max(
      lower_sorted_median(slice(k >= 8 ? k - 8 : 0, k)),
      lower_sorted_median(slice(k + 1, std::min(steps.size(), k + 9))));
}

/// The specification: between two successive values the line breaks at a Dry
/// sample; with only Missing samples between, when the step from value to
/// value is over 5/4 of the local step between values, or has no other to be
/// judged by; with nothing between, when the step is over 3 times the local
/// step of all the samples.
Expected oracle(const core::TimeSeries& s) {
  const auto x = s.samples();
  std::vector<std::size_t> at;  // the values' indices in the series
  Expected e;
  for (std::size_t i = 0; i < x.size(); ++i) {
    if (x[i].is_value()) {
      at.push_back(i);
      e.times.push_back(s.times()[i]);
      e.values.push_back(x[i].value().value_or(0.0));
    }
  }
  const std::vector<std::int64_t> steps = plain_steps(s.times());
  const std::vector<std::int64_t> value_steps = plain_steps(e.times);
  const auto breaks = [&](std::size_t k) {  // between values k and k + 1
    if (std::ranges::any_of(x.subspan(at[k], at[k + 1] - at[k]),
                            &core::Sample::is_dry)) {
      return true;
    }
    if (at[k + 1] == at[k] + 1) {
      const auto local = plain_local(steps, at[k]);
      return local and steps[at[k]] > 3 * *local;
    }
    const auto local = plain_local(value_steps, k);
    return not local or 4 * value_steps[k] > 5 * *local;
  };
  std::size_t lo = 0;
  for (std::size_t k = 0; k + 1 < at.size(); ++k) {
    if (breaks(k)) {
      e.runs.emplace_back(lo, k + 1);
      e.gaps.emplace_back(value_steps[k]);
      lo = k + 1;
    }
  }
  if (not at.empty()) {
    e.runs.emplace_back(lo, at.size());
  }
  if (e.times.size() >= 2) {
    e.step = upper_sorted_median(steps).transform(
        [](std::int64_t ms) { return Duration{ms}; });
  }
  return e;
}

/// The run ending the polyline from run j: the first k >= j with gaps[k] >=
/// d, else the last run (gaps.size()).
std::size_t linear_polyline_end(std::span<const Duration> gaps, std::size_t j,
                                Duration d) {
  const auto rest = gaps.subspan(j);
  const auto it =
      std::ranges::find_if(rest, [d](Duration g) { return g >= d; });
  return j + static_cast<std::size_t>(it - rest.begin());
}

/// A generator with a fixed seed: a failure must reproduce.
std::mt19937_64 fixed_rng(std::uint32_t stream) {
  std::seed_seq seed{2026U, 12U, 21U, stream};
  return std::mt19937_64{seed};
}

/// A random series: segments of 1, 5, 15 or 60 minute cadence, outages of
/// 2 to 10 steps, and Missing and Dry samples alone, in blocks or
/// alternating.
core::TimeSeries random_series(std::mt19937_64& rng) {
  const std::vector<Duration> cadences{1min, 5min, 15min, 60min};
  std::uniform_int_distribution<std::size_t> size_of{0, 300};
  std::uniform_int_distribution<std::size_t> pick_cadence{0, 3};
  std::uniform_int_distribution<int> percent{0, 99};
  std::uniform_int_distribution<std::int64_t> outage{2, 10};
  const std::size_t n = size_of(rng);
  core::TimeAxis times;
  std::vector<core::Sample> samples;
  Duration step = cadences[pick_cadence(rng)];
  core::Time t = t0;
  bool alternating = false;
  for (std::size_t i = 0; i < n; ++i) {
    const int roll = percent(rng);
    if (roll < 5) {
      step = cadences[pick_cadence(rng)];
    }
    if (roll >= 5 and roll < 8) {
      alternating = not alternating;
    }
    const bool gap = percent(rng) < 4;
    t += gap ? step * outage(rng) : step;
    times.push_back(t);
    const int kind = percent(rng);
    if (alternating) {
      samples.push_back(i % 2 == 0 ? val(1.0) : missing);
    } else if (kind < 8) {
      samples.push_back(missing);
    } else if (kind < 12) {
      samples.push_back(dry);
    } else {
      samples.push_back(val(static_cast<double>(kind) - 50.0));
    }
  }
  return series(std::move(times), std::move(samples));
}

/// Values whose runs are separated by exactly `gaps` (each >= 2 ms): a Dry
/// sample 1 ms after each value but the last breaks every run.
core::TimeSeries with_gaps(const std::vector<Duration>& gaps) {
  core::TimeAxis times{t0};
  std::vector<core::Sample> samples{val(0)};
  for (const Duration g : gaps) {
    times.push_back(times.back() + 1ms);
    samples.push_back(dry);
    times.push_back(times.back() + (g - 1ms));
    samples.push_back(val(0));
  }
  return series(std::move(times), std::move(samples));
}

}  // namespace

TEST_CASE("an empty series has no samples, runs or step",
          "[view][plot_series]") {
  const view::PlotSeries p = view::PlotSeries::make(core::TimeSeries{});
  const view::PlotSeries default_constructed;
  CHECK(p == default_constructed);
  CHECK(p.empty());
  CHECK(p.times().empty());
  CHECK(p.values().empty());
  CHECK(p.runs().empty());
  CHECK(p.runs().begin() == p.runs().end());
  CHECK(p.runs().gaps().empty());
  CHECK_FALSE(p.step());
  CHECK_FALSE(p.runs().run_of(0));
  CHECK_FALSE(p.nearest(t0, 1h));
}

TEST_CASE("one sample is one run of one, with no step", "[view][plot_series]") {
  const view::PlotSeries p = view::PlotSeries::make(every(1h, {val(2.5)}));
  CHECK(p.size() == 1);
  CHECK(p.values()[0] == 2.5);
  CHECK(p.times()[0] == t0);
  CHECK(runs_of(p) == std::vector<Span>{{0, 1}});
  CHECK(p.runs().gaps().empty());
  CHECK_FALSE(p.step());
  CHECK(p.runs().run_of(0) == run(0));
  CHECK_FALSE(p.runs().run_of(1));
  CHECK(p.runs().polyline_end(run(0), 1h) == run(0));
}

TEST_CASE("an all-Missing or all-Dry series packs to nothing",
          "[view][plot_series]") {
  const auto all_missing = view::PlotSeries::make(
      every(6min, std::vector<core::Sample>(10, missing)));
  CHECK(all_missing.empty());
  CHECK(all_missing.runs().empty());
  CHECK_FALSE(all_missing.step());
  const auto all_dry =
      view::PlotSeries::make(every(6min, std::vector<core::Sample>(10, dry)));
  CHECK(all_dry == all_missing);
  // One value among Missing samples: one run, still no step.
  const auto one = view::PlotSeries::make(every(6min, {missing, val(1), dry}));
  CHECK(runs_of(one) == std::vector<Span>{{0, 1}});
  CHECK_FALSE(one.step());
}

TEST_CASE("packing keeps the value samples in order", "[view][plot_series]") {
  const auto s = every(
      10min, {val(1), missing, val(2), dry, dry, val(3), val(4), missing});
  const view::PlotSeries p = view::PlotSeries::make(s);
  CHECK(std::vector<double>(p.values().begin(), p.values().end()) ==
        std::vector<double>{1, 2, 3, 4});
  CHECK(std::vector<core::Time>(p.times().begin(), p.times().end()) ==
        std::vector<core::Time>{t0, t0 + 20min, t0 + 50min, t0 + 60min});
  // The Missing reading doubles the step, and Dry samples always break.
  CHECK(runs_of(p) == std::vector<Span>{{0, 1}, {1, 2}, {2, 4}});
  CHECK(gaps_of(p) == std::vector<Duration>{20min, 30min});
  // The step counts every sample's time, Missing and Dry included.
  CHECK(p.step() == 10min);
}

TEST_CASE("alternating Dry gives one run per value", "[view][plot_series]") {
  std::vector<core::Sample> samples;
  samples.reserve(200);
  for (int i = 0; i < 200; ++i) {
    samples.push_back(i % 2 == 0 ? val(static_cast<double>(i)) : dry);
  }
  const view::PlotSeries p = view::PlotSeries::make(every(1min, samples));
  REQUIRE(p.size() == 100);
  REQUIRE(p.runs().size() == 100);
  for (std::size_t j = 0; j < p.runs().size(); ++j) {
    CHECK(p.runs()[run(j)] == core::Window{.lo = j, .hi = j + 1});
  }
  CHECK(std::ranges::all_of(p.runs().gaps(),
                            [](Duration g) { return g == 2min; }));
  CHECK(p.step() == 1min);
  // Every gap is 2 min: a column of 2 min or less draws them all, a wider
  // one joins them all into one polyline.
  CHECK(p.runs().polyline_end(run(0), 2min) == run(0));
  CHECK(p.runs().polyline_end(run(37), 2min) == run(37));
  CHECK(p.runs().polyline_end(run(0), 3min) == run(99));
}

TEST_CASE("a 60 to 15 to 60 minute cadence change does not break the line",
          "[view][plot_series]") {
  const auto s = at_offsets(cadence({60min, 15min, 60min}, {24, 96, 24}));
  const view::PlotSeries p = view::PlotSeries::make(s);
  CHECK(runs_of(p) == std::vector<Span>{{0, s.size()}});
  CHECK(p.step() == 15min);
}

TEST_CASE("a minority cadence is judged by its own neighbours",
          "[view][plot_series]") {
  // Ten hourly steps inside 200 quarter-hour ones: the series' median step
  // is 15 min, and every hourly step is more than three times that, so a
  // rule on the median would break the hourly stretch at every step
  // (review nate 8). The local rule draws one line.
  const auto s = at_offsets(cadence({15min, 60min, 15min}, {100, 10, 100}));
  const view::PlotSeries p = view::PlotSeries::make(s);
  REQUIRE(p.step() == 15min);
  CHECK(60min > view::gap_step_factor * p.step().value_or(60min));
  CHECK(runs_of(p) == std::vector<Span>{{0, s.size()}});
}

TEST_CASE("an outage breaks the line by its step", "[view][plot_series]") {
  SECTION("three hourly samples absent: a 4 h step breaks") {
    const auto s = at_offsets(cadence({1h, 4h, 1h}, {12, 1, 12}));
    const view::PlotSeries p = view::PlotSeries::make(s);
    CHECK(runs_of(p) == std::vector<Span>{{0, 13}, {13, 26}});
    CHECK(gaps_of(p) == std::vector<Duration>{4h});
  }
  SECTION("a step of exactly three times the local step does not") {
    const auto s = at_offsets(cadence({1h, 3h, 1h}, {12, 1, 12}));
    const view::PlotSeries p = view::PlotSeries::make(s);
    CHECK(p.runs().size() == 1);
  }
  SECTION("three hourly samples Missing: broken by the samples") {
    std::vector<core::Sample> samples(26, val(1));
    samples[12] = samples[13] = samples[14] = missing;
    const view::PlotSeries p = view::PlotSeries::make(every(1h, samples));
    CHECK(runs_of(p) == std::vector<Span>{{0, 12}, {12, 23}});
    CHECK(gaps_of(p) == std::vector<Duration>{4h});
  }
  SECTION("an hour without quarter-hour samples, far from a change") {
    const auto s = at_offsets(cadence({15min, 60min, 15min}, {20, 1, 20}));
    CHECK(runs_of(view::PlotSeries::make(s)) ==
          std::vector<Span>{{0, 21}, {21, 42}});
  }
  SECTION("two outages side by side both break") {
    const auto s = at_offsets(cadence({1h, 5h, 1h}, {12, 2, 12}));
    CHECK(runs_of(view::PlotSeries::make(s)) ==
          std::vector<Span>{{0, 13}, {13, 14}, {14, 27}});
  }
}

TEST_CASE("two absent rows draw through, three break (Q2)",
          "[view][plot_series]") {
  // The strict 3x rule: 18 min of 6-minute data is exactly 3 steps.
  const auto two = at_offsets(cadence({6min, 18min, 6min}, {12, 1, 12}));
  const view::PlotSeries through = view::PlotSeries::make(two);
  CHECK(through.runs().size() == 1);
  const auto three = at_offsets(cadence({6min, 24min, 6min}, {12, 1, 12}));
  const view::PlotSeries broken = view::PlotSeries::make(three);
  CHECK(broken.runs().size() == 2);
}

// ---- Missing samples: a cadence or an outage (K2) ---------------------------

namespace {

/// `n` samples, a value at every `of`-th from the first and Missing between.
std::vector<core::Sample> one_in(std::size_t of, std::size_t n) {
  std::vector<core::Sample> out(n, missing);
  for (std::size_t i = 0; i < n; i += of) {
    out[i] = val(static_cast<double>(i));
  }
  return out;
}

}  // namespace

TEST_CASE("a buoy's half-hourly waves in ten-minute rows are a line",
          "[view][plot_series][missing]") {
  // 41002, January 2026, as recorded: 4,464 rows every 10 minutes, 1,487 of
  // them with a wave height, 30 minutes apart but for one lost report.
  const core::TimeSeries waves = mov::test::view::stdmet_column(
      mov::test::fixture("io/ndbc/4100212026.txt.gz"),
      core::Quantity::wave_height);
  const view::PlotSeries p = view::PlotSeries::make(waves);
  REQUIRE(waves.size() == 4'464);
  REQUIRE(p.size() == 1'487);
  CHECK(p.runs().size() == 2);
  CHECK(gaps_of(p) == std::vector<Duration>{60min});
  // The step stays the rows' own.
  CHECK(p.step() == 10min);
}

TEST_CASE("one Missing reading breaks a regular series",
          "[view][plot_series][missing]") {
  // Wherever it falls: near an end one side has few steps or none.
  for (std::size_t at = 1; at < 29; ++at) {
    std::vector<core::Sample> samples(30, val(1));
    samples[at] = missing;
    INFO("Missing at " << at);
    const auto p = view::PlotSeries::make(every(6min, samples));
    CHECK(runs_of(p) == std::vector<Span>{{0, at}, {at, 29}});
    CHECK(gaps_of(p) == std::vector<Duration>{12min});
  }
}

TEST_CASE("a cadence change among Missing rows does not break the line",
          "[view][plot_series][missing]") {
  // A value in every 10-minute row, then in every third, and back.
  std::vector<core::Sample> samples(40, val(1));
  std::ranges::copy(one_in(3, 90), std::back_inserter(samples));
  samples.insert(samples.end(), 40, val(2));
  const auto p = view::PlotSeries::make(every(10min, samples));
  CHECK(p.size() == 110);
  CHECK(p.runs().size() == 1);
  CHECK(p.step() == 10min);
}

TEST_CASE("Missing samples before the first value and after the last",
          "[view][plot_series][missing]") {
  std::vector<core::Sample> samples(50, missing);
  std::ranges::fill(samples.begin() + 10, samples.begin() + 30, val(1));
  const auto p = view::PlotSeries::make(every(6min, samples));
  CHECK(runs_of(p) == std::vector<Span>{{0, 20}});
  // And around a cadence of every second row.
  std::vector<core::Sample> sparse(5, missing);
  std::ranges::copy(one_in(2, 41), std::back_inserter(sparse));
  sparse.insert(sparse.end(), 5, missing);
  CHECK(runs_of(view::PlotSeries::make(every(6min, sparse))) ==
        std::vector<Span>{{0, 21}});
}

TEST_CASE("every second value Missing throughout is a cadence",
          "[view][plot_series][missing]") {
  const auto p = view::PlotSeries::make(every(6min, one_in(2, 101)));
  CHECK(runs_of(p) == std::vector<Span>{{0, 51}});
  CHECK(p.step() == 6min);
  // Three values are enough: each of the two steps is judged by the other.
  CHECK(run_count(every(6min, one_in(2, 5))) == 1);
}

TEST_CASE("an outage inside a cadence of Missing rows breaks the line",
          "[view][plot_series][missing]") {
  std::vector<core::Sample> samples = one_in(3, 91);
  SECTION("one report lost") {
    samples[45] = missing;
    const auto p = view::PlotSeries::make(every(10min, samples));
    CHECK(runs_of(p) == std::vector<Span>{{0, 15}, {15, 30}});
    CHECK(gaps_of(p) == std::vector<Duration>{60min});
  }
  SECTION("three lost in a row, and one more soon after") {
    samples[30] = samples[33] = samples[36] = samples[45] = missing;
    const auto p = view::PlotSeries::make(every(10min, samples));
    CHECK(gaps_of(p) == std::vector<Duration>{120min, 60min});
  }
  SECTION("the second report and the second last") {
    samples[3] = samples[87] = missing;
    const auto p = view::PlotSeries::make(every(10min, samples));
    CHECK(gaps_of(p) == std::vector<Duration>{60min, 60min});
  }
  SECTION("a Dry reading between two values") {
    samples[46] = dry;
    CHECK(gaps_of(view::PlotSeries::make(every(10min, samples))) ==
          std::vector<Duration>{30min});
  }
}

TEST_CASE("Missing and absent rows are judged by the step between values",
          "[view][plot_series][missing]") {
  // Values every 30 minutes; the rows between are Missing, one of them or
  // both absent, so row steps of 10, 20 and 30 minutes mix.
  core::TimeAxis times;
  std::vector<core::Sample> samples;
  const auto row = [&](Duration at, core::Sample x) {
    times.push_back(t0 + at);
    samples.push_back(x);
  };
  for (int k = 0; k < 20; ++k) {
    const Duration at = k * 30min;
    row(at, val(1));
    if (k % 4 != 0) {
      row(at + 10min, missing);
    }
    if (k % 4 == 1) {
      row(at + 20min, missing);
    }
  }
  SECTION("no value is lost: a line") {
    row(20 * 30min, val(1));
    CHECK(run_count(series(times, samples)) == 1);
  }
  SECTION("one is: a break") {
    row(21 * 30min, val(1));
    CHECK(gaps_of(view::PlotSeries::make(series(times, samples))) ==
          std::vector<Duration>{60min});
  }
}

TEST_CASE("a quarter of the local step is allowed for jitter",
          "[view][plot_series][missing]") {
  // Values every 20 minutes with a Missing row between; one comes late.
  const auto late_by = [](Duration late) {
    core::TimeAxis times;
    std::vector<core::Sample> samples;
    for (int k = 0; k < 41; ++k) {
      const bool value = k % 2 == 0;
      times.push_back(t0 + (k * 10min) + (k == 20 ? late : 0ms));
      samples.push_back(value ? val(1) : missing);
    }
    return run_count(series(times, samples));
  };
  CHECK(late_by(0ms) == 1);
  CHECK(late_by(5min) == 1);
  CHECK(late_by(5min + 1ms) == 2);
  CHECK(late_by(-5min) == 1);
  CHECK(late_by(-5min - 1ms) == 2);
}

TEST_CASE("two values with only Missing between them are not joined",
          "[view][plot_series][missing]") {
  // No other step between values shows a cadence.
  const auto p =
      view::PlotSeries::make(every(6min, {val(1), missing, missing, val(2)}));
  CHECK(runs_of(p) == std::vector<Span>{{0, 1}, {1, 2}});
}

TEST_CASE("a value alone between two outages is a run of one",
          "[view][plot_series][missing]") {
  std::vector<core::Sample> samples(60, val(1));
  std::ranges::fill(samples.begin() + 20, samples.begin() + 40, missing);
  samples[30] = val(5);
  CHECK(runs_of(view::PlotSeries::make(every(6min, samples))) ==
        std::vector<Span>{{0, 20}, {20, 21}, {21, 41}});
}

TEST_CASE("what the Missing rule takes for a cadence",
          "[view][plot_series][missing]") {
  // Known limits (docs/chart-design.md section 5.1): it sees only the steps
  // between values, and at most 8 on a side.
  std::vector<core::Sample> samples(60, val(1));
  const auto runs_with_every_second_lost = [&samples](std::size_t times) {
    for (std::size_t k = 0; k < times; ++k) {
      samples[21 + (2 * k)] = missing;
    }
    return run_count(every(6min, samples));
  };
  SECTION("every second reading lost, five times: a break at each") {
    CHECK(runs_with_every_second_lost(5) == 6);
  }
  SECTION("ten times: a cadence of 12 minutes, so a line") {
    CHECK(runs_with_every_second_lost(10) == 1);
  }
  SECTION("one reading lost just before a slower cadence") {
    // Values every 6 minutes, one lost two steps before every third row.
    samples.resize(30, val(1));
    samples[27] = missing;
    std::ranges::copy(one_in(3, 60), std::back_inserter(samples));
    CHECK(run_count(every(6min, samples)) == 1);
  }
}

TEST_CASE("the gap rule near the ends uses the side it has",
          "[view][plot_series]") {
  SECTION("a long first step is judged by the steps after it") {
    const auto s = at_offsets(cadence({10h, 1h}, {1, 10}));
    CHECK(runs_of(view::PlotSeries::make(s)) ==
          std::vector<Span>{{0, 1}, {1, 12}});
  }
  SECTION("a long last step is judged by the steps before it") {
    const auto s = at_offsets(cadence({1h, 10h}, {10, 1}));
    CHECK(runs_of(view::PlotSeries::make(s)) ==
          std::vector<Span>{{0, 11}, {11, 12}});
  }
  SECTION("one outage near the start does not hide the next (lower middle)") {
    // Steps 1 h, 5 h, 4 h, then hourly: at the 4 h step the two steps
    // before are 1 h and 5 h, whose lower middle is 1 h, so it breaks (the
    // upper middle, 5 h, would draw it through). Review c4-nate N1.
    const auto s = at_offsets(cadence({1h, 5h, 4h, 1h}, {1, 1, 1, 10}));
    CHECK(runs_of(view::PlotSeries::make(s)) ==
          std::vector<Span>{{0, 2}, {2, 3}, {3, 14}});
  }
  SECTION("the same near the end") {
    // Hourly, then 4 h, 5 h, 1 h: the two steps after the 4 h are 5 h and
    // 1 h.
    const auto s = at_offsets(cadence({1h, 4h, 5h, 1h}, {10, 1, 1, 1}));
    CHECK(runs_of(view::PlotSeries::make(s)) ==
          std::vector<Span>{{0, 11}, {11, 12}, {12, 14}});
  }
  SECTION("two samples have no neighbouring step: no break by step") {
    const auto s = at_offsets({Duration::zero(), 24h * 365});
    const view::PlotSeries p = view::PlotSeries::make(s);
    CHECK(runs_of(p) == std::vector<Span>{{0, 2}});
    CHECK(p.step() == 24h * 365);
  }
  SECTION("a regular series is one run, its step the cadence") {
    const auto p = view::PlotSeries::make(
        every(6min, std::vector<core::Sample>(50, val(0))));
    CHECK(runs_of(p) == std::vector<Span>{{0, 50}});
    CHECK(p.step() == 6min);
  }
}

TEST_CASE("equal times cannot reach a PlotSeries", "[view][plot_series]") {
  // The design's "identical times" case: TimeSeries refuses them, so the
  // packed times are strictly increasing by construction.
  CHECK_FALSE(
      core::TimeSeries::make({t0, t0}, {val(1), val(2)}, core::SeriesMeta{}));
}

TEST_CASE("steps and gaps across the whole time range saturate",
          "[view][plot_series]") {
  using Ms = std::chrono::milliseconds;
  const core::Time lowest{Ms{std::numeric_limits<std::int64_t>::min()}};
  const core::Time highest{Ms{std::numeric_limits<std::int64_t>::max()}};
  const core::Time zero{Ms{0}};
  SECTION("values at both ends and in the middle: one line") {
    const auto p = view::PlotSeries::make(
        series({lowest, zero, highest}, {val(1), val(2), val(3)}));
    CHECK(runs_of(p) == std::vector<Span>{{0, 3}});
    CHECK(p.step() == Duration::max());
  }
  SECTION("a Missing middle: the gap saturates") {
    const auto p = view::PlotSeries::make(
        series({lowest, zero, highest}, {val(1), missing, val(3)}));
    CHECK(gaps_of(p) == std::vector<Duration>{Duration::max()});
    CHECK(p.runs().polyline_end(run(0), Duration::max()) == run(0));
  }
}

TEST_CASE("runs answer by index", "[view][plot_series]") {
  // Runs [0, 2) [2, 3) [3, 6) [6, 7) with gaps 3, 9, 2 steps.
  const auto s = every(
      1min, {val(0), val(1), missing, missing, val(2), dry, dry, dry, dry, dry,
             dry, dry, dry, val(3), val(4), val(5), missing, val(6)});
  const view::PlotSeries p = view::PlotSeries::make(s);
  REQUIRE(runs_of(p) == std::vector<Span>{{0, 2}, {2, 3}, {3, 6}, {6, 7}});
  CHECK(p.runs()[run(2)] == core::Window{.lo = 3, .hi = 6});
  CHECK(std::vector<std::size_t>(p.runs().ends().begin(),
                                 p.runs().ends().end()) ==
        std::vector<std::size_t>{2, 3, 6, 7});
  CHECK(gaps_of(p) == std::vector<Duration>{3min, 9min, 2min});
  CHECK(p.runs().run_of(0) == run(0));
  CHECK(p.runs().run_of(1) == run(0));
  CHECK(p.runs().run_of(2) == run(1));
  CHECK(p.runs().run_of(5) == run(2));
  CHECK(p.runs().run_of(6) == run(3));
  CHECK_FALSE(p.runs().run_of(7));
  // A polyline from run 0 that joins gaps under 4 min ends at run 1, before
  // the 9 min gap; one that joins under 10 min runs to the last run.
  CHECK(p.runs().polyline_end(run(0), 4min) == run(1));
  CHECK(p.runs().polyline_end(run(0), 3min) == run(0));
  CHECK(p.runs().polyline_end(run(2), 3min) == run(3));
  CHECK(p.runs().polyline_end(run(2), 2min) == run(2));
  CHECK(p.runs().polyline_end(run(0), 10min) == run(3));
  CHECK(p.runs().polyline_end(run(1), Duration::zero()) == run(1));
  CHECK(p.runs().polyline_end(run(1), -5min) == run(1));
  // The last run ends its own polyline.
  CHECK(p.runs().polyline_end(run(3), 1h) == run(3));
}

TEST_CASE("PlotSeries is a regular value", "[view][plot_series]") {
  const auto s = every(1min, {val(0), missing, val(1), val(2)});
  const view::PlotSeries a = view::PlotSeries::make(s);
  view::PlotSeries b = a;
  CHECK(a == b);
  const view::PlotSeries c = std::move(b);
  CHECK(c == a);
  CHECK(view::PlotSeries::make(s) == a);
  CHECK_FALSE(view::PlotSeries::make(every(1min, {val(0), val(1)})) == a);
}

TEST_CASE("PlotSeries::make agrees with the gap rule on random series",
          "[view][plot_series][property]") {
  std::mt19937_64 rng = fixed_rng(1);
  for (int trial = 0; trial < 400; ++trial) {
    const core::TimeSeries s = random_series(rng);
    const view::PlotSeries p = view::PlotSeries::make(s);
    const Expected e = oracle(s);
    INFO("trial " << trial << ", " << s.size() << " samples");
    REQUIRE(std::ranges::equal(p.times(), e.times));
    REQUIRE(std::ranges::equal(p.values(), e.values));
    REQUIRE(runs_of(p) == e.runs);
    REQUIRE(gaps_of(p) == e.gaps);
    REQUIRE(p.step() == e.step);
    // The runs cover the packed arrays, each non-empty, in order.
    const std::span<const std::size_t> ends = p.runs().ends();
    if (not p.empty()) {
      REQUIRE(ends.front() > 0);
      REQUIRE(ends.back() == p.size());
    }
    REQUIRE(std::ranges::adjacent_find(ends, std::greater_equal{}) ==
            ends.end());
    for (std::size_t i = 0; i < p.size(); ++i) {
      const std::optional<RunIndex> j = p.runs().run_of(i);
      REQUIRE(j.has_value());
      const core::Window w = p.runs()[j.value_or(RunIndex{})];
      REQUIRE((w.lo <= i and i < w.hi));
    }
  }
}

TEST_CASE("polyline_end agrees with a linear scan",
          "[view][plot_series][property]") {
  std::mt19937_64 rng = fixed_rng(2);
  std::uniform_int_distribution<std::int64_t> gap_ms{2, 200};
  std::uniform_int_distribution<std::size_t> random_count{1, 70};
  // The tree's edges (a power of two and either side of it) by name, then
  // seeded sizes.
  std::vector<std::size_t> counts{1, 2,  3,  4,  5,  7,  8,
                                  9, 15, 16, 17, 63, 64, 65};
  for (int i = 0; i < 40; ++i) {
    counts.push_back(random_count(rng));
  }
  for (const std::size_t count : counts) {
    std::vector<Duration> gaps;
    gaps.reserve(count);
    for (std::size_t k = 0; k < count; ++k) {
      gaps.emplace_back(gap_ms(rng));
    }
    const view::PlotSeries p = view::PlotSeries::make(with_gaps(gaps));
    INFO(count << " gaps");
    REQUIRE(gaps_of(p) == gaps);
    for (std::size_t j = 0; j < p.runs().size(); ++j) {
      for (const Duration d : {Duration{-1}, Duration::zero(), Duration{1},
                               Duration{2}, Duration{50}, Duration{100},
                               Duration{150}, Duration{201}, Duration::max()}) {
        REQUIRE(p.runs().polyline_end(run(j), d) ==
                run(linear_polyline_end(gaps, j, d)));
      }
      if (j < gaps.size()) {
        REQUIRE(p.runs().polyline_end(run(j), gaps[j]) == run(j));
        REQUIRE(p.runs().polyline_end(run(0), gaps[j]) ==
                run(linear_polyline_end(gaps, 0, gaps[j])));
      }
    }
  }
}

TEST_CASE("joined_before agrees with polyline_end",
          "[view][plot_series][property]") {
  CHECK_FALSE(view::Runs{}.joined_before(0, 1h));
  std::mt19937_64 rng = fixed_rng(5);
  for (int trial = 0; trial < 60; ++trial) {
    const view::PlotSeries p = view::PlotSeries::make(random_series(rng));
    const view::Runs& runs = p.runs();
    INFO("trial " << trial << ", " << runs.size() << " runs");
    // Every gap's own width too, where < and >= must agree.
    std::vector<Duration> limits{Duration::zero(), 1ms, Duration::max()};
    std::ranges::copy(runs.gaps() | std::views::take(20),
                      std::back_inserter(limits));
    for (const Duration d : limits) {
      REQUIRE_FALSE(runs.joined_before(0, d));
      REQUIRE_FALSE(runs.joined_before(p.size(), d));
      for (std::size_t i = 1; i < p.size(); ++i) {
        const RunIndex before = runs.run_of(i - 1).value_or(RunIndex{});
        const RunIndex own = runs.run_of(i).value_or(RunIndex{});
        REQUIRE(runs.joined_before(i, d) ==
                (runs.polyline_end(before, d) >= own));
      }
    }
  }
}

TEST_CASE("index() holds the values and agrees with a scan",
          "[view][plot_series][property]") {
  std::mt19937_64 rng = fixed_rng(4);
  // Long series too, so the queries reach the index's levels; values from
  // few integers, so ties are common (the first occurrence wins).
  std::uniform_int_distribution<int> small{-3, 3};
  std::uniform_int_distribution<int> percent{0, 99};
  std::vector<core::TimeSeries> cases;
  cases.reserve(65);
  for (int trial = 0; trial < 60; ++trial) {
    cases.push_back(random_series(rng));
  }
  for (const std::size_t n : {std::size_t{1}, std::size_t{31}, std::size_t{33},
                              std::size_t{1000}, std::size_t{4099}}) {
    std::vector<core::Sample> samples;
    samples.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
      samples.push_back(
          percent(rng) < 5 ? missing : val(static_cast<double>(small(rng))));
    }
    cases.push_back(every(1min, std::move(samples)));
  }
  for (const core::TimeSeries& s : cases) {
    const view::PlotSeries p = view::PlotSeries::make(s);
    INFO(s.size() << " samples, " << p.size() << " values");
    const std::span<const double> values = p.values();
    REQUIRE(p.index().size() == p.size());
    REQUIRE(p.index().values().data() == values.data());  // one copy
    std::uniform_int_distribution<std::size_t> position{0, p.size()};
    std::vector<core::Window> windows{{.lo = 0, .hi = p.size()}};
    std::ranges::copy(p.runs(), std::back_inserter(windows));
    for (int k = 0; k < 40; ++k) {
      const std::size_t a = position(rng);
      const std::size_t b = position(rng);
      windows.push_back({.lo = std::min(a, b), .hi = std::max(a, b)});
    }
    for (const core::Window w : windows) {
      const auto window = values.subspan(w.lo, w.hi - w.lo);
      const auto at = [&](auto it) {
        return w.lo + static_cast<std::size_t>(it - window.begin());
      };
      const std::optional<view::Extrema> expected =
          window.empty() ? std::nullopt
                         : std::optional{view::Extrema{
                               .min = at(std::ranges::min_element(window)),
                               .max = at(std::ranges::max_element(window))}};
      REQUIRE(p.index().query(w) == expected);
    }
  }
}

TEST_CASE("nearest returns a packed index", "[view][plot_series][nearest]") {
  // A Missing sample sits between the two values: the TimeSeries index of
  // the second value is 2, its packed index 1 (review c4-ben 1).
  const view::PlotSeries p =
      view::PlotSeries::make(every(10min, {val(1), missing, val(3)}));
  CHECK(p.nearest(t0 + 15min, 5min) == 1);
  CHECK(p.values()[p.nearest(t0 + 15min, 5min).value_or(0)] == 3);
  // At the Missing sample's time both values are 10 min away: the earlier.
  CHECK(p.nearest(t0 + 10min, 10min) == 0);
  CHECK_FALSE(p.nearest(t0 + 10min, 9min));
  CHECK_FALSE(p.nearest(t0, -1ms));
}

TEST_CASE("nearest_time finds the closest time within the tolerance",
          "[view][plot_series][nearest]") {
  const std::vector<core::Time> times{t0, t0 + 10min, t0 + 20min, t0 + 60min};
  const auto near = [&](core::Time at, Duration tolerance) {
    return view::nearest_time(times, at, tolerance);
  };
  CHECK(near(t0 + 4min, 5min) == 0);
  CHECK(near(t0 + 6min, 5min) == 1);
  CHECK(near(t0 + 5min, 5min) == 0);  // a tie: the earlier sample
  CHECK(near(t0 + 40min, 20min) == 2);
  CHECK_FALSE(near(t0 + 40min, 19min));
  CHECK(near(t0 + 20min, Duration::zero()) == 2);
  CHECK_FALSE(near(t0 + 20min, -1ms));
  CHECK(near(t0 - 1h, 1h) == 0);
  CHECK(near(t0 + 2h, 1h) == 3);
  CHECK_FALSE(near(t0 + 2h, 59min));
  CHECK_FALSE(view::nearest_time({}, t0, 1h));
}

TEST_CASE("nearest_time is exact for times far apart",
          "[view][plot_series][nearest]") {
  using Ms = std::chrono::milliseconds;
  const core::Time lowest{Ms{std::numeric_limits<std::int64_t>::min()}};
  const core::Time highest{Ms{std::numeric_limits<std::int64_t>::max()}};
  const std::vector<core::Time> times{lowest, highest};
  const auto near = [&](std::int64_t at, Duration tolerance) {
    return view::nearest_time(times, core::Time{Ms{at}}, tolerance);
  };
  // From 0 the lowest time is 2^63 ms away, past int64; the highest 2^63 - 1.
  CHECK(near(0, Duration::max()) == 1);
  CHECK(near(-1, Duration::max()) == 0);
  CHECK_FALSE(near(-1, Duration::max() - 1ms));
  CHECK(view::nearest_time(times, highest, Duration::zero()) == 1);
  CHECK(view::nearest_time(times, lowest, Duration::zero()) == 0);
}

TEST_CASE("nearest_time agrees with a linear scan on random times",
          "[view][plot_series][nearest][property]") {
  std::mt19937_64 rng = fixed_rng(3);
  std::uniform_int_distribution<std::int64_t> step{1, 20};
  std::uniform_int_distribution<std::int64_t> offset{-30, 400};
  std::uniform_int_distribution<std::int64_t> tolerance{-2, 25};
  for (int trial = 0; trial < 300; ++trial) {
    std::vector<core::Time> times;
    core::Time t = t0;
    for (int i = 0; i < trial % 25; ++i) {
      t += Duration{step(rng)};
      times.push_back(t);
    }
    const core::Time at = t0 + Duration{offset(rng)};
    const Duration tol{tolerance(rng)};
    // The first closest time (min_element keeps the first of equals, the
    // earlier), kept if within the tolerance: if it is not, no time is.
    const auto from_at = [at](core::Time x) {
      return x < at ? at - x : x - at;
    };
    const auto closest = std::ranges::min_element(times, {}, from_at);
    const std::optional<std::size_t> expected =
        closest != times.end() and tol >= Duration::zero() and
                from_at(*closest) <= tol
            ? std::optional{static_cast<std::size_t>(closest - times.begin())}
            : std::nullopt;
    INFO("trial " << trial);
    REQUIRE(view::nearest_time(times, at, tol) == expected);
  }
}

TEST_CASE("a moved-from PlotSeries has no step left over",
          "[view][plot_series]") {
  auto made = core::TimeSeries::make(
      {t0, t0 + 6min},
      {core::finite_or_missing(1.0), core::finite_or_missing(2.0)},
      core::SeriesMeta{});
  REQUIRE(made.has_value());
  view::PlotSeries from = view::PlotSeries::make(*made);
  REQUIRE(from.step() == Duration{6min});
  const view::PlotSeries to = std::move(from);
  CHECK(to.step() == Duration{6min});
  // Its step is that of the no samples it holds, as make's would be.
  // NOLINTBEGIN(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
  CHECK(from.empty());
  CHECK_FALSE(from.step().has_value());
  // NOLINTEND(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
}

TEST_CASE("nearest_on_line reads the line, never across a break",
          "[view][plot_series][nearest]") {
  // Waves every 30 minutes in 10-minute rows; the report at 90 is lost.
  std::vector<core::Sample> samples;
  for (int row = 0; row <= 18; ++row) {
    samples.push_back(row % 3 == 0 and row != 9 ? val(row)
                                                : core::Sample{missing});
  }
  const view::PlotSeries p = view::PlotSeries::make(every(10min, samples));
  REQUIRE(p.runs().size() == 2);  // values 0 to 2, and 3 to 5
  CHECK(p.nearest_on_line(t0) == 0);
  CHECK(p.nearest_on_line(t0 + 10min) == 0);
  CHECK(p.nearest_on_line(t0 + 15min) == 0);  // a tie: the earlier
  CHECK(p.nearest_on_line(t0 + 20min) == 1);
  CHECK(p.nearest_on_line(t0 + 60min) == 2);
  CHECK_FALSE(p.nearest_on_line(t0 + 61min));
  CHECK_FALSE(p.nearest_on_line(t0 + 119min));
  CHECK(p.nearest_on_line(t0 + 120min) == 3);
  CHECK(p.nearest_on_line(t0 + 180min) == 5);
  // Outside the line, and without one.
  CHECK_FALSE(p.nearest_on_line(t0 - 1ms));
  CHECK_FALSE(p.nearest_on_line(t0 + 180min + 1ms));
  CHECK_FALSE(view::PlotSeries{}.nearest_on_line(t0));
}
