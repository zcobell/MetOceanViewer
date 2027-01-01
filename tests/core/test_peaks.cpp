// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The peaks of a model and a gauge (docs/phase6-design.md section 3.3): a
// storm that peaks at 3.0 m at hour 30 on a tide of half a meter, a gauge
// every 6 minutes, a run every 30.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "series_ops_helpers.hpp"
#include "skill_helpers.hpp"
#include "test_helpers.hpp"

namespace core = mov::core;
using core::AtEdge;
using core::Dry;
using core::Extreme;
using core::Gap;
using core::LengthUnit;
using core::longest_filled_step;
using core::Missing;
using core::NoPeakNearby;
using core::NotModeled;
using core::NotObserved;
using core::Peak;
using core::PeakDifference;
using core::PeakResult;
using core::PeakWithheld;
using core::Point;
using core::Quantity;
using core::Sample;
using core::SeriesMeta;
using core::Time;
using core::TimeRange;
using mov::test::at_minute;
using mov::test::at_ms;
using mov::test::minutes_between;
using mov::test::navd_meters;
using mov::test::near;
using mov::test::pair_of;
using mov::test::series_of_rows;
using mov::test::val;
using std::chrono::milliseconds;
using std::chrono::minutes;

namespace {

constexpr std::int64_t hour = 60;  // minutes
constexpr std::int64_t storm_end = 96 * hour;
const TimeRange whole = minutes_between(0, storm_end + 1);

double storm(double h) {
  const double surge = 2.5 * std::exp(-std::pow((h - 30.0) / 4.0, 2.0));
  return surge + (0.5 * std::cos(2.0 * std::numbers::pi * (h - 30.0) / 12.0));
}

// A triangle of 6 hours around hour `top`.
double tide_at(double h, double top, double height) {
  return std::max(0.0, height - (std::abs(h - top) * height / 3.0));
}

// An M2 tide with a high water at hour 30.
double m2(double h, double amplitude) {
  return amplitude * std::cos(2.0 * std::numbers::pi * (h - 30.0) / 12.42);
}

template <class Level>
std::vector<Point> sampled(std::int64_t step, Level level) {
  return core::to_vector(
      std::views::iota(std::int64_t{0}, (storm_end / step) + 1) |
      std::views::transform([step, level](std::int64_t i) {
        return Point{.time = at_minute(i * step),
                     .sample = val(level(static_cast<double>(i * step) /
                                         static_cast<double>(hour)))};
      }));
}

std::vector<Point> gauge() { return sampled(6, storm); }

// The run: `late` hours late, `by` higher.
std::vector<Point> run(double late, double by) {
  return sampled(30, [=](double h) { return storm(h - late) + by; });
}

// `rows` with `sample` from minute `first` up to `end`, or without them.
std::vector<Point> with(std::vector<Point> rows, std::int64_t first,
                        std::int64_t end, Sample sample) {
  for (Point& p : rows) {
    if (at_minute(first) <= p.time and p.time < at_minute(end)) {
      p.sample = sample;
    }
  }
  return rows;
}
std::vector<Point> without(std::vector<Point> rows, std::int64_t first,
                           std::int64_t end) {
  std::erase_if(rows, [&](const Point& p) {
    return at_minute(first) <= p.time and p.time < at_minute(end);
  });
  return rows;
}

PeakResult peaks_of(const std::vector<Point>& observed,
                    const std::vector<Point>& modeled,
                    const TimeRange& asked = whole,
                    const SeriesMeta& meta = navd_meters()) {
  return peaks(
      pair_of(series_of_rows(observed, meta), series_of_rows(modeled, meta)),
      asked);
}

PeakDifference difference(const PeakResult& result) {
  const auto* found = std::get_if<PeakDifference>(&result);
  REQUIRE(found != nullptr);
  return *found;
}

template <class Reason>
Reason withheld(const PeakResult& result) {
  const auto* why = std::get_if<PeakWithheld>(&result);
  REQUIRE(why != nullptr);
  const auto* reason = std::get_if<Reason>(why);
  REQUIRE(reason != nullptr);
  return *reason;
}

Gap between(std::int64_t last, std::int64_t first) {
  return {.last_before = at_minute(last), .first_after = at_minute(first)};
}
Gap after(std::int64_t last) {
  return {.last_before = at_minute(last), .first_after = std::nullopt};
}

// A peak of one sample.
Peak sample_peak(double value, std::int64_t minute) {
  return {
      .value = value, .first = at_minute(minute), .last = at_minute(minute)};
}

std::optional<Time> time_of(const std::optional<Extreme>& e) {
  return e.transform([](const Extreme& x) { return x.time; });
}

}  // namespace

// ---- both peaks seen --------------------------------------------------------

TEST_CASE("peaks: a run that is late and low", "[core][skill][peaks]") {
  const PeakDifference d = difference(peaks_of(gauge(), run(1.5, -0.2)));
  CHECK(d.unit == core::Unit{core::LengthUnit::meter});
  CHECK(d.observed == sample_peak(3.0, 30 * hour));
  CHECK(d.modeled.first == at_minute((31 * hour) + 30));
  CHECK(d.modeled.length() == minutes{0});
  CHECK(near(d.height(), -0.2));
  CHECK(d.delay() == minutes{90});
  CHECK(d.step == minutes{30});
  CHECK(d.rounded_delay() == minutes{90});
  CHECK(d.beyond_reach == std::nullopt);
}

TEST_CASE("peaks: an outage far from both does not withhold",
          "[core][skill][peaks]") {
  const auto silent = GENERATE(Sample{Missing{}}, Sample{Dry{}});
  const PeakResult full = peaks_of(gauge(), run(1.5, -0.2));
  CHECK(peaks_of(with(gauge(), 50 * hour, 70 * hour, silent), run(1.5, -0.2)) ==
        full);
  CHECK(peaks_of(gauge(), with(run(1.5, -0.2), 50 * hour, 70 * hour, silent)) ==
        full);
}

TEST_CASE("peaks: a few missing samples hide nothing, one dry sample does",
          "[core][skill][peaks]") {
  const std::int64_t top = 30 * hour;
  const auto holed = with(gauge(), top + 6, top + 36, Sample{Missing{}});
  const PeakDifference d = difference(peaks_of(holed, run(0.5, 0.0)));
  CHECK(d.observed.first == at_minute(top));
  CHECK(d.step == minutes{36});  // coarser there than the run's 30 minutes
  CHECK(d.rounded_delay() == minutes{0});

  const auto dried = with(gauge(), top + 6, top + 12, Sample{Dry{}});
  CHECK(withheld<NotObserved>(peaks_of(dried, run(0.5, 0.0))).gap ==
        between(top, top + 12));
}

TEST_CASE("peaks: an hourly gauge has no gaps, a longer step is one",
          "[core][skill][peaks]") {
  const TimeRange span = minutes_between(0, 301);
  const auto rows_every = [](milliseconds step) {
    constexpr std::array levels{0.0, 1.0, 2.0, 1.0, 0.0};
    std::vector<Point> rows;
    rows.reserve(levels.size());
    for (const double level : levels) {
      rows.push_back({.time = at_minute(0) +
                              (step * static_cast<std::int64_t>(rows.size())),
                      .sample = val(level)});
    }
    return rows;
  };
  const auto model = rows_every(minutes{60});
  CHECK(difference(peaks_of(rows_every(minutes{60}), model, span)).step ==
        minutes{60});
  CHECK(
      difference(peaks_of(rows_every(longest_filled_step), model, span)).step ==
      longest_filled_step);
  CHECK(std::holds_alternative<PeakWithheld>(peaks_of(
      rows_every(longest_filled_step + milliseconds{1}), model, span)));
}

TEST_CASE("peaks: two equal spring tides", "[core][skill][peaks]") {
  const auto tides = [](double first, double second) {
    return [=](double h) {
      return tide_at(h, 20.0, first) + tide_at(h, 80.0, second);
    };
  };
  const auto observed = sampled(6, tides(2.0, 2.0));
  SECTION("the model's is looked for beside the first") {
    const auto d = difference(peaks_of(observed, sampled(30, tides(1.8, 1.8))));
    CHECK(d.observed.first == at_minute(20 * hour));
    CHECK(d.modeled.first == at_minute(20 * hour));
    CHECK(d.beyond_reach == std::nullopt);
  }
  SECTION("a higher one of the run elsewhere is told of") {
    const auto d = difference(peaks_of(observed, sampled(30, tides(1.8, 2.1))));
    CHECK(d.modeled == sample_peak(1.8, 20 * hour));
    CHECK(d.beyond_reach ==
          Extreme{.value = 2.1, .time = at_minute(80 * hour)});
  }
  SECTION("a gap beside the second one counts") {
    const auto result = peaks_of(without(observed, (80 * hour) + 6, 90 * hour),
                                 sampled(30, tides(1.8, 1.7)));
    CHECK(withheld<NotObserved>(result).gap == between(80 * hour, 90 * hour));
  }
}

TEST_CASE("peaks: air pressure peaks at its lowest", "[core][skill][peaks]") {
  const SeriesMeta pressure =
      SeriesMeta::make({.quantity = Quantity::air_pressure,
                        .unit = core::PressureUnit::hectopascal});
  const auto drop = [](double late, double by) {
    return [=](double h) { return 1010.0 - (20.0 * storm(h - late)) + by; };
  };
  const auto d =
      difference(peaks_of(sampled(6, drop(0.0, 0.0)),
                          sampled(30, drop(-1.0, 4.0)), whole, pressure));
  CHECK(d.observed == sample_peak(950.0, 30 * hour));
  CHECK(near(d.height(), 4.0));
  CHECK(d.delay() == minutes{-60});
}

TEST_CASE("peaks: a gauge that rounds is not late", "[core][skill][peaks]") {
  // An M2 tide of 0.4 m, read to 0.1 m every 10 minutes: 0.4 from 29:10 to
  // 30:50. The run is exact and has its peak at 30:00.
  const auto exact = [](double h) { return m2(h, 0.4); };
  const auto coarse = [&](double h) {
    return std::round(exact(h) * 10.0) / 10.0;
  };
  const auto d = difference(peaks_of(sampled(10, coarse), sampled(10, exact),
                                     minutes_between(24 * hour, 36 * hour)));
  CHECK(d.delay() == minutes{0});
  CHECK(d.step == minutes{100});
  CHECK(d.rounded_delay() == minutes{0});
}

TEST_CASE("peaks: an equal value after a lower one is another peak",
          "[core][skill][peaks]") {
  const std::int64_t top = 30 * hour;
  // 3.0 at 30:00 to 30:12 with one sample missing, 2.9, and 3.0 again.
  auto rows = with(gauge(), top, top + 18, val(3.0));
  rows = with(rows, top + 6, top + 12, Sample{Missing{}});
  rows = with(rows, top + 18, top + 24, val(2.9));
  rows = with(rows, top + 24, top + 60, val(3.0));
  const auto d = difference(peaks_of(rows, run(0.0, 0.0)));
  CHECK(d.observed == Peak{.value = 3.0,
                           .first = at_minute(top),
                           .last = at_minute(top + 12)});
  CHECK(d.delay() == minutes{-6});
}

TEST_CASE("peaks: the reach begins and ends with the observed peak",
          "[core][skill][peaks]") {
  // Observed 2.0 from 38:00 to 42:00: the model's top at 47:30 is within six
  // hours of its end, at 48:00 it is at their edge.
  const auto observed =
      sampled(6, [](double h) { return std::min(2.0, tide_at(h, 40.0, 6.0)); });
  const auto top_at = [&](double top) {
    return peaks_of(observed, sampled(30, [top](double h) {
                      return tide_at(h, top, 1.5);
                    }));
  };
  const auto d = difference(top_at(47.5));
  CHECK(d.observed.length() == minutes{240});
  CHECK(d.delay() == minutes{450});
  CHECK(d.step == minutes{240});
  CHECK(d.rounded_delay() == minutes{480});
  CHECK(difference(top_at(32.5)).delay() == minutes{-450});
  CHECK(std::holds_alternative<PeakWithheld>(top_at(48.0)));
}

TEST_CASE("peaks: a rounded tide against itself", "[core][skill][peaks]") {
  const auto exact = [](double h) { return m2(h, 0.3); };
  const auto coarse = [&](double h) {
    return std::round(exact(h) * 100.0) / 100.0;
  };
  const TimeRange tide = minutes_between(24 * hour, 36 * hour);
  // 0.30 for 18 minutes either way.
  const auto both =
      difference(peaks_of(sampled(6, coarse), sampled(6, coarse), tide));
  CHECK(both.delay() == minutes{0});
  CHECK(both.step == minutes{36});
  // Only the model is rounded, as in a file with few digits.
  const auto model =
      difference(peaks_of(sampled(6, exact), sampled(6, coarse), tide));
  CHECK(model.delay() == minutes{0});
  CHECK(model.step == minutes{36});
}

// ---- not observed -----------------------------------------------------------

TEST_CASE("peaks: the gauge fails before landfall and returns two days later",
          "[core][skill][peaks]") {
  // What is left of the observations peaks at a tide: +2.3 m, days off.
  const std::int64_t fails = 24 * hour;
  const std::int64_t returns = 77 * hour;
  const auto rows =
      GENERATE_COPY(without(gauge(), fails, returns),
                    with(gauge(), fails, returns, Sample{Missing{}}),
                    with(gauge(), fails, returns, Sample{Dry{}}));
  const auto why = withheld<NotObserved>(peaks_of(rows, run(1.5, -0.2)));
  CHECK(why.gap == between(fails - 6, returns));
  CHECK(time_of(why.modeled) == at_minute((31 * hour) + 30));
}

TEST_CASE("peaks: the gauge never returns", "[core][skill][peaks]") {
  const auto rows = without(gauge(), 24 * hour, storm_end + 1);
  const auto why = withheld<NotObserved>(peaks_of(rows, run(1.5, -0.2)));
  CHECK(why.gap == after((24 * hour) - 6));
  CHECK(time_of(why.modeled) == at_minute((31 * hour) + 30));
}

TEST_CASE("peaks: the gauge's highest value is the last before a gap",
          "[core][skill][peaks]") {
  // The run peaks early, where the gauge still worked.
  const std::int64_t fails = 29 * hour;
  const auto rows = without(gauge(), fails, 40 * hour);
  const auto why = withheld<NotObserved>(peaks_of(rows, run(-3.0, 0.0)));
  CHECK(why.gap == between(fails - 6, 40 * hour));
  CHECK(time_of(why.modeled) == at_minute(27 * hour));
}

TEST_CASE("peaks: a plateau whose end touches a gap", "[core][skill][peaks]") {
  const std::int64_t top = 30 * hour;
  const auto flat = with(gauge(), top - 30, top + 31, val(3.0));
  const auto rows = without(flat, top + 6, top + (4 * hour));
  // The first of the equal values is half an hour before the gap.
  CHECK(withheld<NotObserved>(peaks_of(rows, run(-1.0, 0.0))).gap ==
        between(top, top + (4 * hour)));
}

TEST_CASE("peaks: the time compared ends while the water rises",
          "[core][skill][peaks]") {
  // The gauge did not stop: the range did, at either end.
  const auto end = withheld<AtEdge>(
      peaks_of(gauge(), run(1.5, -0.2), minutes_between(0, 28 * hour)));
  CHECK(end.observed.time == at_minute((28 * hour) - 6));
  CHECK(end.modeled.time == at_minute((28 * hour) - 30));
  const auto begin = withheld<AtEdge>(peaks_of(
      gauge(), run(-1.5, -0.2), minutes_between(32 * hour, storm_end)));
  CHECK(begin.observed.time == at_minute(32 * hour));
  // A plateau that begins well before the end and lasts to it.
  const auto flat = with(gauge(), 25 * hour, 28 * hour, val(3.0));
  CHECK(withheld<AtEdge>(
            peaks_of(flat, run(-4.0, 0.0), minutes_between(0, 28 * hour)))
            .observed.time == at_minute(25 * hour));
}

TEST_CASE("peaks: a gauge that stops before the end has a gap, not an edge",
          "[core][skill][peaks]") {
  const auto rows = without(gauge(), 26 * hour, storm_end + 1);
  const TimeRange range = minutes_between(0, 28 * hour);
  CHECK(withheld<NotObserved>(peaks_of(rows, run(1.5, -0.2), range)).gap ==
        after((26 * hour) - 6));
  // An hour and less without a value is no gap.
  CHECK(withheld<AtEdge>(peaks_of(rows, run(1.5, -0.2),
                                  minutes_between(0, (26 * hour) + 54)))
            .observed.time == at_minute((26 * hour) - 6));
}

TEST_CASE("peaks: the gauge fails on the falling side",
          "[core][skill][peaks]") {
  const auto rows = without(gauge(), 33 * hour, 60 * hour);
  SECTION("after both peaks: they are compared") {
    const auto d = difference(peaks_of(rows, run(1.5, -0.2)));
    CHECK(d.delay() == minutes{90});
  }
  SECTION("before the run's: the water may have risen again") {
    const auto why = withheld<NotObserved>(peaks_of(rows, run(4.0, 0.0)));
    CHECK(why.gap == between((33 * hour) - 6, 60 * hour));
    CHECK(time_of(why.modeled) == at_minute(34 * hour));
  }
}

TEST_CASE("peaks: without an observed value there is only the model's",
          "[core][skill][peaks]") {
  const auto why = withheld<NotObserved>(peaks_of(
      with(gauge(), 0, storm_end + 1, Sample{Missing{}}), run(0.0, 0.0)));
  CHECK(why.gap == Gap{});
  CHECK(why.modeled == Extreme{.value = 3.0, .time = at_minute(30 * hour)});
}

// ---- not modeled ------------------------------------------------------------

TEST_CASE("peaks: a run that is dry at the peak", "[core][skill][peaks]") {
  const auto dried = with(run(0.5, 0.0), 29 * hour, 32 * hour, Sample{Dry{}});
  const auto why = withheld<NotModeled>(peaks_of(gauge(), dried));
  CHECK(why.gap == between((29 * hour) - 30, 32 * hour));
  CHECK(why.observed == Extreme{.value = 3.0, .time = at_minute(30 * hour)});
}

TEST_CASE("peaks: the observed peak falls into a gap of the run",
          "[core][skill][peaks]") {
  // Its highest value three hours later is clear of the gap.
  const auto holed = without(run(3.0, 0.0), 29 * hour, 31 * hour);
  const auto why = withheld<NotModeled>(peaks_of(gauge(), holed));
  CHECK(why.gap == between((29 * hour) - 30, 31 * hour));
  CHECK(why.observed.time == at_minute(30 * hour));
}

TEST_CASE("peaks: the end of the observed plateau falls into the run's gap",
          "[core][skill][peaks]") {
  // Observed 3.0 from 29:00 to 31:00. The run is silent from 29:20 to 33:10;
  // of what is left, its tide at 25:00 is the highest near by.
  const auto flat = with(gauge(), 1740, 1861, val(3.0));
  const auto tide = [](double h) { return tide_at(h, 25.0, 2.0); };
  const auto silent = without(sampled(10, tide), 1760, 1990);
  const auto why = withheld<NotModeled>(peaks_of(flat, silent));
  CHECK(why.gap == between(1750, 1990));
  CHECK(why.observed == Extreme{.value = 3.0, .time = at_minute(1740)});
}

TEST_CASE("peaks: the model's peak touches a gap of its own",
          "[core][skill][peaks]") {
  // The gap begins two hours after the observed peak, at the run's highest.
  const auto holed = without(run(2.0, 0.0), (32 * hour) + 30, 36 * hour);
  const auto why = withheld<NotModeled>(peaks_of(gauge(), holed));
  CHECK(why.gap == between(32 * hour, 36 * hour));
}

TEST_CASE("peaks: a run at another time, or without a value",
          "[core][skill][peaks]") {
  const Extreme observed{.value = 3.0, .time = at_minute(30 * hour)};
  const auto no_value =
      with(run(0.0, 0.0), 0, storm_end + 1, Sample{Missing{}});
  const auto other_time = std::vector<Point>{
      {.time = at_minute(storm_end + 500), .sample = val(1.0)}};
  for (const auto& modeled : {no_value, other_time, std::vector<Point>{}}) {
    const auto why = withheld<NotModeled>(peaks_of(gauge(), modeled));
    CHECK(why == NotModeled{.gap = {}, .observed = observed});
  }
}

// ---- no peak nearby ---------------------------------------------------------

TEST_CASE("peaks: the run still rises at the end of the reach",
          "[core][skill][peaks]") {
  const auto why = withheld<NoPeakNearby>(peaks_of(gauge(), run(10.0, 0.0)));
  CHECK(why.observed.time == at_minute(30 * hour));
  CHECK(why.modeled == Extreme{.value = 3.0, .time = at_minute(40 * hour)});
}

TEST_CASE("peaks: the run already falls at the start of the reach",
          "[core][skill][peaks]") {
  const auto why = withheld<NoPeakNearby>(peaks_of(gauge(), run(-10.0, 0.0)));
  CHECK(why.modeled == Extreme{.value = 3.0, .time = at_minute(20 * hour)});
}

TEST_CASE("peaks: the reach is six hours, and no more",
          "[core][skill][peaks]") {
  // Triangles: the run's top is the highest value within reach, and a peak
  // only with a lower value beyond it that is still within reach.
  const auto observed =
      sampled(6, [](double h) { return tide_at(h, 40.0, 2.0); });
  const auto top_at = [&](double top) {
    return peaks_of(observed, sampled(30, [top](double h) {
                      return tide_at(h, top, 1.5);
                    }));
  };
  CHECK(difference(top_at(45.5)).delay() == minutes{330});
  CHECK(difference(top_at(34.5)).delay() == minutes{-330});
  CHECK(withheld<NoPeakNearby>(top_at(46.0)).modeled.time ==
        at_minute(46 * hour));
  CHECK(withheld<NoPeakNearby>(top_at(34.0)).modeled.time ==
        at_minute(34 * hour));
}

TEST_CASE("peaks: the reach ends at the time compared",
          "[core][skill][peaks]") {
  // The run ends an hour after the observed peak, still rising.
  const auto short_run = without(run(3.0, 0.0), (31 * hour) + 1, storm_end + 1);
  const auto why = withheld<NoPeakNearby>(
      peaks_of(gauge(), short_run, minutes_between(0, 40 * hour)));
  CHECK(why.modeled.time == at_minute(31 * hour));
}

TEST_CASE("peaks: the first six hours of a run", "[core][skill][peaks]") {
  // The observed peak is 2 hours into the time compared: the reach is cut.
  const auto d = difference(
      peaks_of(gauge(), run(1.0, 0.1), minutes_between(28 * hour, storm_end)));
  CHECK(d.delay() == minutes{60});
}

TEST_CASE(
    "a time lies in a gap when no value is at it, or near it on both sides",
    "[core][peaks][gap]") {
  // At 0, 1, 2, 5 and 6 h.
  const core::TimeSeries level = mov::test::make_series(
      {at_minute(0), at_minute(60), at_minute(120), at_minute(300),
       at_minute(360)},
      {val(0.0), val(1.0), val(2.0), val(1.0), val(0.0)});
  const core::TimeRange day = minutes_between(0, 420);
  const auto in_gap = [&](std::int64_t minute) {
    return lies_in_gap(level, day, at_minute(minute));
  };
  CHECK_FALSE(in_gap(0));
  CHECK_FALSE(in_gap(30));
  CHECK_FALSE(in_gap(120));
  CHECK(in_gap(121));
  CHECK(in_gap(200));
  CHECK_FALSE(in_gap(300));
  CHECK_FALSE(in_gap(330));

  SECTION("past the last value it goes to the end of the range") {
    CHECK_FALSE(in_gap(390));
    CHECK(lies_in_gap(level, minutes_between(0, 422), at_minute(390)));
    CHECK(lies_in_gap(level, minutes_between(-62, 420), at_minute(-10)));
  }
  SECTION("a series of longer steps has longer ones") {
    CHECK_FALSE(lies_in_gap(level, day, at_minute(200), std::chrono::hours{3}));
  }
  SECTION("a dry sample is one, however short") {
    const core::TimeSeries dry =
        mov::test::make_series({at_minute(0), at_minute(6), at_minute(12)},
                               {val(0.0), core::Sample{core::Dry{}}, val(0.0)});
    CHECK(lies_in_gap(dry, minutes_between(0, 13), at_minute(8)));
  }
}

namespace {

// The model is `delay` later and 0.25 higher.
PeakDifference late_by(milliseconds delay, milliseconds step) {
  return PeakDifference{
      .unit = LengthUnit::meter,
      .observed = {.value = 1.5, .first = at_ms(0), .last = at_ms(0)},
      .modeled = {.value = 1.75,
                  .first = at_ms(delay.count()),
                  .last = at_ms(delay.count())},
      .step = step,
      .beyond_reach = std::nullopt};
}

}  // namespace

TEST_CASE("PeakDifference: height and delay are modeled minus observed",
          "[core][skill][peaks]") {
  CHECK(late_by(minutes{84}, minutes{30}).height() == 0.25);
  CHECK(late_by(minutes{84}, minutes{30}).delay() == minutes{84});
  CHECK(late_by(minutes{-6}, minutes{6}).delay() == minutes{-6});
  CHECK(late_by(minutes{74}, minutes{30}).rounded_delay() == minutes{60});
}

TEST_CASE("PeakDifference: the delay is between the middles",
          "[core][skill][peaks]") {
  const auto delay = [](Peak observed, Peak modeled) {
    return PeakDifference{.unit = LengthUnit::meter,
                          .observed = observed,
                          .modeled = modeled,
                          .step = minutes{6},
                          .beyond_reach = std::nullopt}
        .delay();
  };
  constexpr Peak held{.value = 1.0, .first = at_ms(0), .last = at_ms(4000)};
  constexpr Peak sharp{.value = 1.0, .first = at_ms(2000), .last = at_ms(2000)};
  constexpr Peak late{.value = 1.0, .first = at_ms(9000), .last = at_ms(9000)};
  CHECK(held.length() == milliseconds{4000});
  CHECK(sharp.length() == milliseconds{0});
  CHECK(delay(held, held) == milliseconds{0});
  CHECK(delay(held, sharp) == milliseconds{0});
  CHECK(delay(sharp, held) == milliseconds{0});
  CHECK(delay(held, late) == milliseconds{7000});
  CHECK(delay(late, held) == milliseconds{-7000});
}
