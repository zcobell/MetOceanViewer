// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// PlotSeries (mov/view/plot_series.hpp; docs/chart-design.md §5.1, K2):
// packing, the per-series step, the local gap rule and the runs with their
// gap tree, on hand-made series and against a brute-force oracle on seeded
// random ones; and nearest (§5.7) at run time. nearest's compile-time cases
// are in test_plot_series_constexpr.cpp.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <random>
#include <span>
#include <utility>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/view/plot_series.hpp"

namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;
using Duration = core::Time::duration;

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

/// Offsets of `counts[k]` steps of `steps[k]`, one segment after another,
/// starting at zero.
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
  for (std::size_t j = 0; j < p.runs().size(); ++j) {
    const core::Window w = p.runs()[j];
    out.emplace_back(w.lo, w.hi);
  }
  return out;
}

std::vector<Duration> gaps_of(const view::PlotSeries& p) {
  return {p.runs().gaps().begin(), p.runs().gaps().end()};
}

// ---- The oracle: the gap rule written out plainly ---------------------------

/// The upper-middle median of `steps` by sorting; nullopt when empty.
std::optional<std::int64_t> sorted_median(std::vector<std::int64_t> steps) {
  if (steps.empty()) {
    return std::nullopt;
  }
  std::ranges::sort(steps);
  return steps[steps.size() / 2];
}

/// What PlotSeries::make should hold for `s`, computed sample by sample
/// (times within +-2^62 ms, so no step saturates).
struct Expected {
  std::vector<core::Time> times;
  std::vector<double> values;
  std::vector<Span> runs;
  std::vector<Duration> gaps;
  std::optional<Duration> step;
};

Expected oracle(const core::TimeSeries& s) {
  const auto t = s.times();
  const auto x = s.samples();
  std::vector<std::int64_t> steps;
  for (std::size_t k = 0; k + 1 < t.size(); ++k) {
    steps.push_back((t[k + 1] - t[k]).count());
  }
  const auto breaks = [&](std::size_t k) {
    if (not x[k].is_value() or not x[k + 1].is_value()) {
      return true;
    }
    const auto at = [&](std::size_t i) {
      return steps.begin() + static_cast<std::ptrdiff_t>(i);
    };
    const std::size_t lo = k >= 8 ? k - 8 : 0;
    const std::size_t hi = std::min(steps.size(), k + 9);
    const auto before = sorted_median({at(lo), at(k)});
    const auto after = sorted_median({at(k + 1), at(hi)});
    if (not before and not after) {
      return false;
    }
    const std::int64_t local = std::max(before.value_or(0), after.value_or(0));
    return steps[k] > 3 * local;
  };
  Expected e;
  std::size_t lo = 0;
  for (std::size_t i = 0; i < x.size(); ++i) {
    if (not x[i].is_value()) {
      continue;
    }
    if (not e.times.empty() and (i == 0 or breaks(i - 1))) {
      e.runs.emplace_back(lo, e.times.size());
      e.gaps.push_back(t[i] - e.times.back());
      lo = e.times.size();
    }
    e.times.push_back(t[i]);
    e.values.push_back(x[i].value().value_or(0.0));
  }
  if (not e.times.empty()) {
    e.runs.emplace_back(lo, e.times.size());
  }
  if (e.times.size() >= 2) {
    const auto median = sorted_median(steps);
    e.step = median.transform([](std::int64_t ms) { return Duration{ms}; });
  }
  return e;
}

/// The first k >= j with gaps[k] >= d, by a linear scan.
std::optional<std::size_t> linear_next_gap(std::span<const Duration> gaps,
                                           std::size_t j, Duration d) {
  for (std::size_t k = j; k < gaps.size(); ++k) {
    if (gaps[k] >= d) {
      return k;
    }
  }
  return std::nullopt;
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

}  // namespace

TEST_CASE("an empty series has no samples, runs or step",
          "[view][plot_series]") {
  const view::PlotSeries p = view::PlotSeries::make(core::TimeSeries{});
  CHECK(p == view::PlotSeries{});
  CHECK(p.empty());
  CHECK(p.times().empty());
  CHECK(p.values().empty());
  CHECK(p.runs().empty());
  CHECK(p.runs().gaps().empty());
  CHECK_FALSE(p.step());
  CHECK_FALSE(p.runs().run_of(0));
  CHECK_FALSE(p.runs().next_gap_at_least(0, 1ms));
}

TEST_CASE("one sample is one run of one, with no step",
          "[view][plot_series]") {
  const view::PlotSeries p = view::PlotSeries::make(every(1h, {val(2.5)}));
  CHECK(p.size() == 1);
  CHECK(p.values()[0] == 2.5);
  CHECK(p.times()[0] == t0);
  CHECK(runs_of(p) == std::vector<Span>{{0, 1}});
  CHECK(p.runs().gaps().empty());
  CHECK_FALSE(p.step());
  CHECK(p.runs().run_of(0) == 0);
  CHECK_FALSE(p.runs().run_of(1));
}

TEST_CASE("an all-Missing or all-Dry series packs to nothing",
          "[view][plot_series]") {
  const auto all_missing =
      view::PlotSeries::make(every(6min, std::vector<core::Sample>(10, missing)));
  CHECK(all_missing.empty());
  CHECK(all_missing.runs().empty());
  CHECK_FALSE(all_missing.step());
  const auto all_dry =
      view::PlotSeries::make(every(6min, std::vector<core::Sample>(10, dry)));
  CHECK(all_dry == view::PlotSeries{});
  // One value among Missing samples: one run, still no step.
  const auto one = view::PlotSeries::make(every(6min, {missing, val(1), dry}));
  CHECK(runs_of(one) == std::vector<Span>{{0, 1}});
  CHECK_FALSE(one.step());
}

TEST_CASE("packing keeps the value samples in order",
          "[view][plot_series]") {
  const auto s = every(10min, {val(1), missing, val(2), dry, dry, val(3),
                               val(4), missing});
  const view::PlotSeries p = view::PlotSeries::make(s);
  CHECK(std::vector<double>(p.values().begin(), p.values().end()) ==
        std::vector<double>{1, 2, 3, 4});
  CHECK(std::vector<core::Time>(p.times().begin(), p.times().end()) ==
        std::vector<core::Time>{t0, t0 + 20min, t0 + 50min, t0 + 60min});
  // A Missing breaks the line, and so does a Dry sample.
  CHECK(runs_of(p) == std::vector<Span>{{0, 1}, {1, 2}, {2, 4}});
  CHECK(gaps_of(p) == std::vector<Duration>{20min, 30min});
  // The step counts every sample's time, Missing and Dry included.
  CHECK(p.step() == 10min);
}

TEST_CASE("alternating Missing gives one run per value",
          "[view][plot_series]") {
  std::vector<core::Sample> samples;
  for (int i = 0; i < 200; ++i) {
    samples.push_back(i % 2 == 0 ? val(static_cast<double>(i)) : missing);
  }
  const view::PlotSeries p = view::PlotSeries::make(every(1min, samples));
  REQUIRE(p.size() == 100);
  REQUIRE(p.runs().size() == 100);
  for (std::size_t j = 0; j < p.runs().size(); ++j) {
    CHECK(p.runs()[j] == core::Window{.lo = j, .hi = j + 1});
  }
  CHECK(std::ranges::all_of(p.runs().gaps(),
                            [](Duration g) { return g == 2min; }));
  CHECK(p.step() == 1min);
  // Every gap is 2 min: a column of 2 min or less draws them all, a wider
  // one joins them all into one polyline.
  CHECK(p.runs().next_gap_at_least(0, 2min) == 0);
  CHECK(p.runs().next_gap_at_least(37, 2min) == 37);
  CHECK_FALSE(p.runs().next_gap_at_least(0, 3min));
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
  SECTION("two samples have no neighbouring step: no break by step") {
    const auto s = at_offsets({Duration::zero(), 24h * 365});
    const view::PlotSeries p = view::PlotSeries::make(s);
    CHECK(runs_of(p) == std::vector<Span>{{0, 2}});
    CHECK(p.step() == 24h * 365);
  }
  SECTION("a regular series is one run, its step the cadence") {
    const auto p =
        view::PlotSeries::make(every(6min, std::vector<core::Sample>(50, val(0))));
    CHECK(runs_of(p) == std::vector<Span>{{0, 50}});
    CHECK(p.step() == 6min);
  }
}

TEST_CASE("equal times cannot reach a PlotSeries", "[view][plot_series]") {
  // The design's "identical times" case: TimeSeries refuses them, so the
  // packed times are strictly increasing by construction.
  CHECK_FALSE(core::TimeSeries::make({t0, t0}, {val(1), val(2)},
                                     core::SeriesMeta{}));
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
    CHECK(p.runs().next_gap_at_least(0, Duration::max()) == 0);
  }
}

TEST_CASE("runs answer by index", "[view][plot_series]") {
  // Runs [0, 2) [2, 3) [3, 6) [6, 7) with gaps 3, 9, 2 steps.
  const auto s = every(1min, {val(0), val(1), missing, missing, val(2), dry,
                              dry, dry, dry, dry, dry, dry, dry, val(3), val(4),
                              val(5), missing, val(6)});
  const view::PlotSeries p = view::PlotSeries::make(s);
  REQUIRE(runs_of(p) == std::vector<Span>{{0, 2}, {2, 3}, {3, 6}, {6, 7}});
  CHECK(std::vector<std::size_t>(p.runs().ends().begin(),
                                 p.runs().ends().end()) ==
        std::vector<std::size_t>{2, 3, 6, 7});
  CHECK(gaps_of(p) == std::vector<Duration>{3min, 9min, 2min});
  CHECK(p.runs().run_of(0) == 0);
  CHECK(p.runs().run_of(1) == 0);
  CHECK(p.runs().run_of(2) == 1);
  CHECK(p.runs().run_of(5) == 2);
  CHECK(p.runs().run_of(6) == 3);
  CHECK_FALSE(p.runs().run_of(7));
  // A polyline from run 0 that joins gaps under 4 min ends at run 1, before
  // the 9 min gap; one that joins under 10 min runs to the end.
  CHECK(p.runs().next_gap_at_least(0, 4min) == 1);
  CHECK(p.runs().next_gap_at_least(0, 3min) == 0);
  CHECK(p.runs().next_gap_at_least(2, 3min) == std::nullopt);
  CHECK(p.runs().next_gap_at_least(2, 2min) == 2);
  CHECK_FALSE(p.runs().next_gap_at_least(0, 10min));
  CHECK(p.runs().next_gap_at_least(1, Duration::zero()) == 1);
  CHECK(p.runs().next_gap_at_least(1, -5min) == 1);
  // The last run has no gap after it.
  CHECK_FALSE(p.runs().next_gap_at_least(3, Duration::zero()));
  CHECK_FALSE(p.runs().next_gap_at_least(99, 1min));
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
    // The runs cover the packed arrays, non-empty and in order.
    if (not p.empty()) {
      REQUIRE(p.runs().ends().back() == p.size());
    }
    REQUIRE(std::ranges::adjacent_find(p.runs().ends(), std::greater_equal{}) ==
            p.runs().ends().end());
    for (std::size_t i = 0; i < p.size(); ++i) {
      const auto j = p.runs().run_of(i);
      REQUIRE(j.has_value());
      const core::Window w = p.runs()[j.value_or(0)];
      REQUIRE((w.lo <= i and i < w.hi));
    }
  }
}

TEST_CASE("the gap tree agrees with a linear scan",
          "[view][plot_series][property]") {
  std::mt19937_64 rng = fixed_rng(2);
  std::uniform_int_distribution<int> percent{0, 99};
  for (int trial = 0; trial < 200; ++trial) {
    // Alternating Missing with random gaps: many runs, every gap chosen.
    std::uniform_int_distribution<std::size_t> size_of{1, 140};
    const std::size_t n = size_of(rng);
    core::TimeAxis times;
    std::vector<core::Sample> samples;
    core::Time t = t0;
    for (std::size_t i = 0; i < n; ++i) {
      t += Duration{1 + percent(rng)};
      times.push_back(t);
      samples.push_back(i % 2 == 0 ? val(0) : missing);
    }
    const view::PlotSeries p =
        view::PlotSeries::make(series(std::move(times), std::move(samples)));
    const std::span<const Duration> gaps = p.runs().gaps();
    INFO("trial " << trial << ", " << gaps.size() << " gaps");
    for (std::size_t j = 0; j <= gaps.size() + 1; ++j) {
      for (const Duration d :
           {Duration{-1}, Duration::zero(), Duration{1}, Duration{50},
            Duration{100}, Duration{150}, Duration{201}, Duration::max()}) {
        REQUIRE(p.runs().next_gap_at_least(j, d) == linear_next_gap(gaps, j, d));
      }
      if (j < gaps.size()) {
        const Duration exact = gaps[j];
        REQUIRE(p.runs().next_gap_at_least(j, exact) == j);
        REQUIRE(p.runs().next_gap_at_least(0, exact) ==
                linear_next_gap(gaps, 0, exact));
      }
    }
  }
}

TEST_CASE("nearest finds the closest time within the tolerance",
          "[view][plot_series][nearest]") {
  const std::vector<core::Time> times{t0, t0 + 10min, t0 + 20min, t0 + 60min};
  CHECK(view::nearest(times, t0 + 4min, 5min) == 0);
  CHECK(view::nearest(times, t0 + 6min, 5min) == 1);
  // A tie goes to the earlier sample.
  CHECK(view::nearest(times, t0 + 5min, 5min) == 0);
  CHECK(view::nearest(times, t0 + 40min, 20min) == 2);
  CHECK_FALSE(view::nearest(times, t0 + 40min, 19min));
  CHECK(view::nearest(times, t0 + 20min, Duration::zero()) == 2);
  CHECK_FALSE(view::nearest(times, t0 + 20min, -1ms));
  CHECK(view::nearest(times, t0 - 1h, 1h) == 0);
  CHECK(view::nearest(times, t0 + 2h, 1h) == 3);
  CHECK_FALSE(view::nearest(times, t0 + 2h, 59min));
  CHECK_FALSE(view::nearest(std::span<const core::Time>{}, t0, 1h));
}

TEST_CASE("nearest is exact for times far apart", "[view][plot_series][nearest]") {
  using Ms = std::chrono::milliseconds;
  const core::Time lowest{Ms{std::numeric_limits<std::int64_t>::min()}};
  const core::Time highest{Ms{std::numeric_limits<std::int64_t>::max()}};
  const std::vector<core::Time> times{lowest, highest};
  // From 0 the lowest time is 2^63 ms away, past int64; the highest 2^63 - 1.
  CHECK(view::nearest(times, core::Time{Ms{0}}, Duration::max()) == 1);
  CHECK(view::nearest(times, core::Time{Ms{-1}}, Duration::max()) == 0);
  CHECK_FALSE(view::nearest(times, core::Time{Ms{-1}}, Duration::max() - 1ms));
  CHECK(view::nearest(times, highest, Duration::zero()) == 1);
  CHECK(view::nearest(times, lowest, Duration::zero()) == 0);
}

TEST_CASE("nearest agrees with a linear scan on random times",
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
    std::optional<std::size_t> best;
    Duration best_distance{};
    for (std::size_t i = 0; i < times.size(); ++i) {
      const Duration d = times[i] < at ? at - times[i] : times[i] - at;
      if (d <= tol and (not best or d < best_distance)) {
        best = i;
        best_distance = d;
      }
    }
    INFO("trial " << trial);
    REQUIRE(view::nearest(times, at, tol) == best);
  }
}
