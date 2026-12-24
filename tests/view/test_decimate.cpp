// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// decimate and visible_range (mov/view/decimate.hpp; docs/chart-design.md
// sections 5.2 and 5.3, K2): hand-made series for each rule (the joins, the
// window's ends, the cap, the markers), the adversaries, and seeded random
// ones against the oracle of decimate_oracle.hpp, which summarizes the
// original series with core::summarize.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "chart_kernel_support.hpp"
#include "decimate_oracle.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/test/fixture.hpp"
#include "mov/view/column_grid.hpp"
#include "mov/view/decimate.hpp"
#include "mov/view/plot_series.hpp"
#include "view_test_support.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using mov::test::view::SplitMix;
using std::chrono::milliseconds;
using view::PlotPoint;
using Points = std::vector<PlotPoint>;
using Lines = std::vector<Points>;

constexpr std::int64_t int64_min = std::numeric_limits<std::int64_t>::min();
constexpr std::int64_t int64_max = std::numeric_limits<std::int64_t>::max();

core::Time at(std::int64_t ms) { return core::Time{milliseconds{ms}}; }

PlotPoint point(std::int64_t ms, double v) { return {.t = at(ms), .v = v}; }

/// A series built sample by sample, times in ms.
class Builder {
 public:
  Builder& value(std::int64_t ms, double v) {
    times_.push_back(at(ms));
    samples_.push_back(core::finite_or_missing(v));
    return *this;
  }
  Builder& missing(std::int64_t ms) {
    times_.push_back(at(ms));
    samples_.emplace_back(core::Missing{});
    return *this;
  }
  Builder& dry(std::int64_t ms) {
    times_.push_back(at(ms));
    samples_.emplace_back(core::Dry{});
    return *this;
  }
  /// Values of v every `step` ms in [from, to).
  Builder& flat(std::int64_t from, std::int64_t to, std::int64_t step,
                double v) {
    for (std::int64_t t = from; t < to; t += step) {
      value(t, v);
    }
    return *this;
  }
  [[nodiscard]] core::TimeSeries series() const {
    auto made = core::TimeSeries::make(times_, samples_, core::SeriesMeta{});
    REQUIRE(made.has_value());
    return *std::move(made);
  }
  [[nodiscard]] view::PlotSeries plot() const {
    return view::PlotSeries::make(series());
  }

 private:
  core::TimeAxis times_;
  std::vector<core::Sample> samples_;
};

core::TimeRange window(std::int64_t begin, std::int64_t end) {
  const auto made = core::TimeRange::make(at(begin), at(end));
  REQUIRE(made.has_value());
  return *made;
}

view::ColumnGrid grid(core::TimeRange w, std::size_t columns) {
  return view::ColumnGrid::make(w, view::Columns::clamped(columns));
}

Lines lines_of(const view::Decimated& d) {
  Lines out;
  for (std::size_t k = 0; k < d.ends.size(); ++k) {
    const std::span<const PlotPoint> line = d.line(k);
    out.emplace_back(line.begin(), line.end());
  }
  return out;
}

/// decimate's answer, held to the oracle and to the stated bounds.
view::Decimated checked(const core::TimeSeries& s, const view::PlotSeries& p,
                        const view::ColumnGrid& g) {
  view::Decimated d = view::decimate(p, g);
  const char* broken = mov::test::view::broken_bound(d, g);
  INFO((broken == nullptr ? "" : broken));
  REQUIRE(broken == nullptr);
  const view::Decimated expected =
      mov::test::view::expected_decimation(s, p, g);
  REQUIRE(d.ends == expected.ends);
  REQUIRE((d.markers == expected.markers));
  REQUIRE((d.points == expected.points));
  return d;
}

view::Decimated checked(const Builder& b, const view::ColumnGrid& g) {
  const core::TimeSeries s = b.series();
  return checked(s, view::PlotSeries::make(s), g);
}

/// One-sample runs, sample k at the sum of the first k gaps (each at least
/// 2 ms): a Dry sample 1 ms after each value breaks the line.
Builder isolated(const std::vector<std::int64_t>& gaps) {
  Builder b;
  std::int64_t t = 0;
  b.value(t, 0.0);
  for (std::size_t k = 0; k < gaps.size(); ++k) {
    b.dry(t + 1);
    t += gaps[k];
    b.value(t, static_cast<double>((k + 1) % 7));
  }
  return b;
}

/// The gaps decimate drew: between one polyline's last sample and the
/// next's first.
std::vector<std::int64_t> drawn_gaps(const view::Decimated& d) {
  std::vector<std::pair<core::Time, core::Time>> polylines;
  for (const Points& line : lines_of(d)) {
    polylines.emplace_back(line.front().t, line.back().t);
  }
  for (const PlotPoint& m : d.markers) {
    polylines.emplace_back(m.t, m.t);
  }
  std::ranges::sort(polylines);
  std::vector<std::int64_t> out;
  for (std::size_t k = 1; k < polylines.size(); ++k) {
    out.push_back((polylines[k].first - polylines[k - 1].second).count());
  }
  return out;
}

}  // namespace

TEST_CASE("decimate draws nothing of a series without a value",
          "[view][decimate]") {
  const view::ColumnGrid g = grid(window(0, 100), 10);
  CHECK((view::decimate(view::PlotSeries{}, g) == view::Decimated{}));
  CHECK((checked(Builder{}.missing(10).missing(20), g) == view::Decimated{}));
}

TEST_CASE("a column gives its first, min, max and last sample in time order",
          "[view][decimate]") {
  const view::ColumnGrid one = grid(window(0, 100), 1);
  SECTION("the minimum before the maximum") {
    const auto d = checked(Builder{}
                               .value(0, 3)
                               .value(10, 4)
                               .value(20, 1)
                               .value(30, 5)
                               .value(40, 9)
                               .value(50, 6),
                           one);
    CHECK((lines_of(d) ==
           Lines{{point(0, 3), point(20, 1), point(40, 9), point(50, 6)}}));
  }
  SECTION("the maximum before the minimum") {
    const auto d = checked(
        Builder{}.value(0, 3).value(10, 9).value(20, 1).value(30, 5), one);
    CHECK((lines_of(d) ==
           Lines{{point(0, 3), point(10, 9), point(20, 1), point(30, 5)}}));
  }
  SECTION("an extreme that is an end sample comes once") {
    const auto d =
        checked(Builder{}.value(0, 1).value(10, 2).value(20, 3), one);
    CHECK((lines_of(d) == Lines{{point(0, 1), point(20, 3)}}));
  }
  SECTION("all values equal: the first and the last") {
    const auto d = checked(Builder{}.flat(0, 100, 1, 2.5), one);
    CHECK((lines_of(d) == Lines{{point(0, 2.5), point(99, 2.5)}}));
  }
  SECTION("equal extremes: the first of each") {
    const auto d = checked(Builder{}
                               .value(0, 5)
                               .value(10, 1)
                               .value(20, 9)
                               .value(30, 1)
                               .value(40, 9)
                               .value(50, 5),
                           one);
    CHECK((lines_of(d) ==
           Lines{{point(0, 5), point(10, 1), point(20, 9), point(50, 5)}}));
  }
}

TEST_CASE("one outlier among equal values and constant steps is kept",
          "[view][decimate]") {
  // A sample a millisecond, 100 to a column; the outlier in column 41.
  Builder b;
  b.flat(0, 4'150, 1, 2.0).value(4'150, -7.0).flat(4'151, 10'000, 1, 2.0);
  const auto d = checked(b, grid(window(0, 10'000), 100));
  CHECK((std::ranges::count(d.points, point(4'150, -7.0)) == 1));
  // Two samples a column, and the outlier.
  CHECK(d.points.size() == 201);
  CHECK(d.ends.size() == 1);
}

TEST_CASE("a gap of a column is drawn, a shorter one joined",
          "[view][decimate]") {
  // Columns of 10 ms. Two runs, the gap between them moved around: 9 ms is
  // shorter than a column wherever it falls, 10 ms never is.
  const view::ColumnGrid g = grid(window(0, 100), 10);
  REQUIRE(g.column_duration() == milliseconds{10});
  for (std::int64_t from = 20; from < 40; ++from) {
    INFO("the first run ends at " << from);
    const auto runs = [from](std::int64_t gap) {
      return Builder{}
          .flat(from - 4, from + 1, 1, 1.0)
          .missing(from + 2)
          .flat(from + gap, from + gap + 5, 1, 2.0);
    };
    CHECK(checked(runs(9), g).ends.size() == 1);
    const auto drawn = checked(runs(10), g);
    REQUIRE(drawn.ends.size() == 2);
    CHECK((drawn.line(0).back() == point(from, 1.0)));
    CHECK((drawn.line(1).front() == point(from + 10, 2.0)));
  }
}

TEST_CASE("every second sample Dry: joined, markers, or capped",
          "[view][decimate]") {
  // Values at 0, 2, 4, ... ms, the ones between Dry: every run is one
  // sample and every gap 2 ms.
  constexpr std::int64_t n = 4'000;
  Builder b;
  for (std::int64_t t = 0; t < n; t += 2) {
    b.value(t, static_cast<double>(t % 14)).dry(t + 1);
  }
  SECTION("columns wider than the gaps: one line") {
    const auto d = checked(b, grid(window(0, n), 1'000));
    CHECK(d.ends.size() == 1);
    CHECK(d.markers.empty());
  }
  SECTION("gaps of a column, at most 256 samples: a marker each") {
    const auto d = checked(b, grid(window(0, 512), 512));
    CHECK(d.points.empty());
    CHECK(d.markers.size() == 256);
  }
  // Past the cap no gap is wider than the 256th widest: all are joined,
  // and the picture does not depend on where the window starts.
  SECTION("one sample more: one line") {
    const auto d = checked(b, grid(window(0, 514), 514));
    CHECK(d.markers.empty());
    REQUIRE(d.ends.size() == 1);
    CHECK((d.points.back() == point(514, 514 % 14)));
  }
  SECTION("2,000 one-sample runs in view: one line") {
    const auto d = checked(b, grid(window(0, n), 4'000));
    CHECK(d.markers.empty());
    CHECK(d.ends.size() == 1);
    CHECK(d.points.size() == 2'000);
  }
  SECTION("a window cut in a gap at both ends: the line goes on") {
    const auto d = checked(b, grid(window(1, 1'001), 1'000));
    REQUIRE(d.ends.size() == 1);
    CHECK((d.points.front() == point(0, 0)));
    CHECK((d.points.back() == point(1'002, 1'002 % 14)));
  }
}

TEST_CASE("a buoy's half-hourly waves are a line at any zoom",
          "[view][decimate]") {
  // 41002, January 2026, in ten-minute rows; one report is lost.
  const core::TimeSeries waves = mov::test::view::stdmet_column(
      mov::test::fixture("io/ndbc/4100212026.txt.gz"),
      core::Quantity::wave_height);
  const view::PlotSeries p = view::PlotSeries::make(waves);
  const std::int64_t end =
      waves.times().back().time_since_epoch().count() + 1;
  constexpr std::int64_t day = 86'400'000;
  for (const std::int64_t days : {3, 7, 14, 30}) {
    for (const std::size_t columns : {800U, 2'560U}) {
      INFO(days << " days, " << columns << " columns");
      const auto d = checked(waves, p, grid(window(end - (days * day), end),
                                            columns));
      CHECK(d.markers.empty());
      CHECK(d.ends.size() <= 2);
    }
  }
}

TEST_CASE("past the cap the widest gaps are drawn", "[view][decimate]") {
  // 1,000 gaps of 10 to 1,009 ms in a scrambled order (389 is coprime to
  // 1,000), each at least a column of 10 ms: the 256th widest is 754.
  std::vector<std::int64_t> gaps;
  std::int64_t span = 1;
  for (std::int64_t k = 0; k < 1'000; ++k) {
    gaps.push_back(10 + (k * 389 % 1'000));
    span += gaps.back();
  }
  const view::ColumnGrid g =
      grid(window(0, span), static_cast<std::size_t>((span / 10) + 1));
  REQUIRE(g.column_duration() == milliseconds{10});
  const auto d = checked(isolated(gaps), g);
  CHECK(d.ends.size() + d.markers.size() == view::max_polylines);
  std::vector<std::int64_t> expected;
  std::ranges::copy_if(gaps, std::back_inserter(expected),
                       [](std::int64_t gap) { return gap >= 755; });
  CHECK(drawn_gaps(d) == expected);
}

TEST_CASE("past the cap equal gaps are drawn or joined alike",
          "[view][decimate]") {
  // Each width of 10 to 509 ms twice: the 256th widest is one of the two of
  // 382, so both are joined, and the 127 widths above it are drawn.
  std::vector<std::int64_t> gaps;
  std::int64_t span = 1;
  for (std::int64_t k = 0; k < 1'000; ++k) {
    gaps.push_back(10 + (k * 389 % 500));
    span += gaps.back();
  }
  const auto d = checked(
      isolated(gaps),
      grid(window(0, span), static_cast<std::size_t>((span / 10) + 1)));
  const std::vector<std::int64_t> drawn = drawn_gaps(d);
  CHECK(drawn.size() == 254);
  CHECK(std::ranges::min(drawn) == 383);
}

TEST_CASE("the window's ends", "[view][decimate]") {
  // Runs [0, 40] and [100, 140], a sample every 10 ms.
  Builder b;
  b.flat(0, 41, 10, 1.0).missing(70).flat(100, 141, 10, 2.0);
  SECTION("inside a run: the sample just outside, on both sides") {
    const auto d = checked(b, grid(window(15, 25), 10));
    CHECK((lines_of(d) == Lines{{point(10, 1), point(20, 1), point(30, 1)}}));
  }
  SECTION("inside a drawn gap: the line starts or ends at the gap") {
    const auto from = checked(b, grid(window(60, 160), 100));
    CHECK((from.line(0).front() == point(100, 2)));
    const auto to = checked(b, grid(window(0, 80), 80));
    CHECK((to.line(0).back() == point(40, 1)));
  }
  SECTION("inside a joined gap: the stroke across it is drawn") {
    // Columns of 100 ms, so the gap of 60 is joined; the grid starts at 0.
    // Shifted data puts an edge inside the gap.
    Builder shifted;
    shifted.flat(40, 81, 10, 1.0).missing(110).flat(140, 181, 10, 2.0);
    const auto from = checked(shifted, grid(window(100, 300), 2));
    CHECK((lines_of(from) ==
           Lines{{point(80, 1), point(140, 2), point(180, 2)}}));
    const auto to = checked(shifted, grid(window(-100, 100), 2));
    CHECK((lines_of(to) == Lines{{point(40, 1), point(80, 1), point(140, 2)}}));
  }
  SECTION("a gap of exactly a column across an end is drawn") {
    // Columns of 60 ms, an edge at 120; the gap of 60 from 80 to 140.
    Builder exact;
    exact.flat(40, 81, 10, 1.0).missing(110).flat(140, 181, 10, 2.0);
    const auto from = checked(exact, grid(window(120, 240), 2));
    CHECK((from.line(0).front() == point(140, 2)));
    const auto to = checked(exact, grid(window(0, 120), 2));
    CHECK((to.line(0).back() == point(80, 1)));
  }
  SECTION("no sample inside, a line across: its two neighbours") {
    const auto d = checked(b, grid(window(11, 19), 8));
    CHECK((lines_of(d) == Lines{{point(10, 1), point(20, 1)}}));
    const auto instant = checked(b, grid(window(15, 16), 2'560));
    CHECK((lines_of(instant) == Lines{{point(10, 1), point(20, 1)}}));
  }
  SECTION("no sample inside, a drawn gap across: nothing") {
    CHECK((checked(b, grid(window(50, 90), 40)) == view::Decimated{}));
  }
  SECTION("before the first sample and after the last: nothing") {
    CHECK((checked(b, grid(window(-50, -10), 40)) == view::Decimated{}));
    CHECK((checked(b, grid(window(150, 190), 40)) == view::Decimated{}));
  }
  SECTION("one instant at a sample: the sample and its neighbours") {
    const auto d = checked(b, grid(window(20, 21), 2'560));
    CHECK((lines_of(d) == Lines{{point(10, 1), point(20, 1), point(30, 1)}}));
  }
  SECTION("one instant at a run's end: the gap after it stays") {
    const auto d = checked(b, grid(window(40, 41), 2'560));
    CHECK((lines_of(d) == Lines{{point(30, 1), point(40, 1)}}));
  }
}

TEST_CASE("one sample is a marker", "[view][decimate]") {
  const Builder b = Builder{}.value(50, 4.0);
  const auto d = checked(b, grid(window(0, 100), 10));
  CHECK(d.points.empty());
  CHECK(d.ends.empty());
  CHECK((d.markers == Points{point(50, 4.0)}));
  // A run cut to one sample by the window is a line, not a marker.
  const auto cut = checked(Builder{}.value(50, 4.0).value(150, 5.0),
                           grid(window(0, 100), 10));
  CHECK(cut.markers.empty());
  CHECK((lines_of(cut) == Lines{{point(50, 4.0), point(150, 5.0)}}));
}

TEST_CASE("the bound of 4 points a column and 2 is reached",
          "[view][decimate]") {
  // Columns of 4 ms holding 2, 1, 3, 2: four distinct points each, and a
  // sample on either side of the grid.
  Builder b;
  for (std::int64_t t = -4; t < 404; t += 4) {
    b.value(t, 2).value(t + 1, 1).value(t + 2, 3).value(t + 3, 2);
  }
  const view::ColumnGrid g = grid(window(0, 400), 100);
  REQUIRE(g.size() == 100);
  CHECK(checked(b, g).points.size() == 402);
}

TEST_CASE("a cadence change alone does not split the line",
          "[view][decimate]") {
  // 60-minute, then 15-minute, then 60-minute steps, at a zoom where a
  // column is shorter than either.
  constexpr std::int64_t minute = 60'000;
  constexpr std::int64_t day = 1'440 * minute;
  Builder b;
  b.flat(0, day, 60 * minute, 1.0)
      .flat(day, 2 * day, 15 * minute, 2.0)
      .flat(2 * day, 3 * day, 60 * minute, 3.0);
  const auto d = checked(b, grid(window(0, 3 * day), 2'560));
  CHECK(d.ends.size() == 1);
  CHECK(d.points.size() == 24 + 96 + 24);
}

TEST_CASE("decimate over the whole of Time", "[view][decimate]") {
  // Columns of more than 2^63 ms, whose duration saturates: a gap can then
  // be drawn inside one column.
  const core::TimeRange all = window(int64_min, int64_max);
  Builder b;
  b.value(int64_min, 1)
      .missing(int64_min + 1)
      .value(-1, 2)
      .value(0, 3)
      .missing(1)
      .value(int64_max - 1, 4)
      .value(int64_max, 5);
  for (const std::size_t n : {1U, 2U, 3U, 2'560U, 65'536U}) {
    INFO(n << " columns");
    const auto d = checked(b, grid(all, n));
    CHECK(d.ends.size() + d.markers.size() >= 1);
  }
}

TEST_CASE("decimate agrees with the summarize oracle on random series",
          "[view][decimate][property]") {
  SplitMix rng{2026};
  for (int trial = 0; trial < 150; ++trial) {
    // Few levels so ties are common; from no Missing to almost all.
    const mov::test::view::SeriesShape shape{
        .size = rng.below(1'500),
        .levels = 1 + rng.below(6),
        .missing_per_mille = trial % 4 == 0 ? 0 : rng.below(950),
        .dry_per_mille = rng.below(50),
        .max_step = 1 + static_cast<std::int64_t>(rng.below(100)),
        .start_ms = rng.between(-100'000, 100'000)};
    const core::TimeSeries s =
        mov::test::view::seeded_series(rng.next(), shape);
    const view::PlotSeries p = view::PlotSeries::make(s);
    const std::int64_t first =
        s.empty() ? 0 : s.times().front().time_since_epoch().count();
    const std::int64_t last =
        s.empty() ? 0 : s.times().back().time_since_epoch().count();
    for (int zoom = 0; zoom < 8; ++zoom) {
      const std::int64_t begin = rng.between(first - 100, last + 100);
      const std::int64_t span =
          1 + rng.between(0, std::max<std::int64_t>(1, (last - first) >> zoom));
      const std::size_t columns = 1 + rng.below(zoom % 2 == 0 ? 2'000 : 50);
      INFO("trial " << trial << ", " << s.size() << " samples, window " << begin
                    << " + " << span << " ms, " << columns << " columns");
      checked(s, p, grid(window(begin, begin + span), columns));
    }
  }
}

TEST_CASE("a pan by whole columns keeps every column's points",
          "[view][decimate][property]") {
  // Few enough gaps that the cap does not act: it alone depends on the
  // window's other columns.
  SplitMix rng{11};
  for (int trial = 0; trial < 15; ++trial) {
    const core::TimeSeries s =
        mov::test::view::seeded_series(rng.next(), {.size = 5'000,
                                                    .levels = 100,
                                                    .missing_per_mille = 10,
                                                    .dry_per_mille = 5,
                                                    .max_step = 20,
                                                    .start_ms = 0});
    const view::PlotSeries p = view::PlotSeries::make(s);
    const view::ColumnGrid before = grid(window(10'000, 30'000), 500);
    const std::int64_t q = before.column_duration().count();
    const std::int64_t by = q * rng.between(-100, 100);
    const view::ColumnGrid after = grid(window(10'000 + by, 30'000 + by), 500);
    // The points and markers inside both grids.
    const core::Time lo = std::max(before.edge(0), after.edge(0));
    const core::Time hi =
        std::min(before.edge(before.size()), after.edge(after.size()));
    const auto shared = [lo, hi](const view::Decimated& d) {
      Points out;
      const auto inside = [lo, hi](const PlotPoint& x) {
        return lo <= x.t and x.t < hi;
      };
      std::ranges::copy_if(d.points, std::back_inserter(out), inside);
      std::ranges::copy_if(d.markers, std::back_inserter(out), inside);
      return out;
    };
    const view::Decimated a = checked(s, p, before);
    const view::Decimated b = checked(s, p, after);
    REQUIRE(a.ends.size() + a.markers.size() < view::max_polylines);
    REQUIRE(b.ends.size() + b.markers.size() < view::max_polylines);
    CHECK((shared(a) == shared(b)));
  }
}

TEST_CASE("visible_range is the range of the values in the window",
          "[view][decimate][visible_range]") {
  Builder b;
  b.value(0, 9).value(10, 1).missing(15).value(20, 4).value(30, -9);
  const view::PlotSeries p = b.plot();
  using Range = std::optional<core::ValueRange>;
  CHECK(view::visible_range(p, window(0, 31)) == Range{{.min = -9, .max = 9}});
  // The samples just outside do not count, at either end.
  CHECK(view::visible_range(p, window(1, 30)) == Range{{.min = 1, .max = 4}});
  CHECK(view::visible_range(p, window(20, 21)) == Range{{.min = 4, .max = 4}});
  // No sample in the window, though a line crosses it.
  CHECK_FALSE(view::visible_range(p, window(21, 30)));
  CHECK_FALSE(view::visible_range(p, window(11, 20)));
  CHECK_FALSE(view::visible_range(p, window(-10, 0)));
  CHECK_FALSE(view::visible_range(p, window(31, 100)));
  CHECK_FALSE(view::visible_range(view::PlotSeries{}, window(0, 1)));
}

TEST_CASE("visible_range agrees with a scan", "[view][decimate][property]") {
  SplitMix rng{5};
  const core::TimeSeries s =
      mov::test::view::seeded_series(5, {.size = 3'000,
                                         .levels = 1'000,
                                         .missing_per_mille = 100,
                                         .dry_per_mille = 0,
                                         .max_step = 10,
                                         .start_ms = 0});
  const view::PlotSeries p = view::PlotSeries::make(s);
  for (int k = 0; k < 200; ++k) {
    const std::int64_t begin = rng.between(-100, 30'000);
    const core::TimeRange w =
        window(begin, begin + 1 + rng.between(0, 20'000 >> rng.below(12)));
    const core::Window in = core::index_window(s.times(), w);
    const std::optional<core::ValueSummary> all =
        core::summarize(s.times().subspan(in.lo, in.hi - in.lo),
                        s.samples().subspan(in.lo, in.hi - in.lo))
            .summary();
    const auto expected = all.transform([](const core::ValueSummary& x) {
      return core::ValueRange{.min = x.min().value, .max = x.max().value};
    });
    REQUIRE(view::visible_range(p, w) == expected);
  }
}
