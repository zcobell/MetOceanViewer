// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A compared station's peak against the highlighted one's
// (mov/view/peak_against.hpp).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "export_test_support.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
#include "mov/view/peak_against.hpp"
#include "mov/view/series_display.hpp"

namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;
using core::VerticalDatum;
using mov::test::must;
using mov::test::exports::discharge;
using mov::test::exports::hourly;
using mov::test::exports::Kind;
using mov::test::exports::observed_at;
using mov::test::exports::predicted_at;
using mov::test::exports::t0;
using mov::test::exports::Values;
using mov::test::exports::wave_height;
using view::PeakAgainst;
using view::PeakComparison;
using view::PeakMissed;
using view::SeriesRole;

namespace {

const Kind mllw = observed_at(VerticalDatum::mllw);

view::ShownSeries shown(const Kind& kind, const Values& values,
                        core::Time first = t0,
                        SeriesRole role = SeriesRole::observed) {
  return view::ShownSeries::make(hourly(kind, values, first), role, 0);
}

}  // namespace

TEST_CASE("A peak is so much higher and so much later than another",
          "[view][peak_against]") {
  const view::ShownSeries first = shown(mllw, {0.0, 1.0, 0.5, 0.25});
  const view::ShownSeries second = shown(mllw, {0.0, 0.5, 0.75, 1.5});
  CHECK(peak_against(second, first, std::nullopt) ==
        PeakComparison{PeakAgainst{.higher = 0.5, .later = 2h, .step = 1h}});
  CHECK(peak_against(first, second, std::nullopt) ==
        PeakComparison{PeakAgainst{.higher = -0.5, .later = -2h, .step = 1h}});
  CHECK(peak_against(first, first, std::nullopt) ==
        PeakComparison{PeakAgainst{.higher = 0.0, .later = 0ms, .step = 1h}});

  SECTION("in the time compared alone") {
    const core::TimeRange early = must(core::TimeRange::make(t0, t0 + 3h));
    CHECK(
        peak_against(second, first, early) ==
        PeakComparison{PeakAgainst{.higher = -0.25, .later = 1h, .step = 1h}});
    const core::TimeRange before = must(core::TimeRange::make(t0 - 3h, t0));
    CHECK_FALSE(peak_against(second, first, before).has_value());
  }
}

TEST_CASE("Heights on two datums do not compare, their times do",
          "[view][peak_against]") {
  const view::ShownSeries on_mllw = shown(mllw, {0.0, 1.0, 0.5});
  const auto against = [&on_mllw](const Kind& kind) {
    return peak_against(shown(kind, {0.0, 0.5, 2.0}), on_mllw, std::nullopt);
  };
  const PeakComparison time_alone{
      PeakAgainst{.higher = std::nullopt, .later = 1h, .step = 1h}};
  CHECK(against(observed_at(VerticalDatum::msl)) == time_alone);
  CHECK(against(Kind{}) == time_alone);  // a datum that nobody stated
  CHECK(against(Kind{.unit = core::LengthUnit::foot,
                     .datum = VerticalDatum::mllw}) == time_alone);
  CHECK(against(Kind{.unit = std::nullopt, .datum = VerticalDatum::mllw}) ==
        time_alone);

  // A station's own zero is no other station's.
  const Kind own_zero = observed_at(VerticalDatum::stnd);
  CHECK(peak_against(shown(own_zero, {0.0, 0.5, 2.0}),
                     shown(own_zero, {0.0, 1.0, 0.5}),
                     std::nullopt) == time_alone);

  // What has no datum needs none.
  CHECK(peak_against(shown(wave_height, {0.0, 0.5, 2.0}),
                     shown(wave_height, {0.0, 1.0, 0.5}), std::nullopt) ==
        PeakComparison{PeakAgainst{.higher = 1.0, .later = 1h, .step = 1h}});
}

TEST_CASE("A predicted water level is compared with an observed one",
          "[view][peak_against]") {
  const view::ShownSeries tide =
      shown(predicted_at(VerticalDatum::mllw), {0.0, 0.5, 0.25}, t0,
            SeriesRole::predicted);
  CHECK(peak_against(tide, shown(mllw, {1.0, 0.5, 0.0}), std::nullopt) ==
        PeakComparison{PeakAgainst{.higher = -0.5, .later = 1h, .step = 1h}});
}

TEST_CASE("Some peaks are not told against another", "[view][peak_against]") {
  const view::ShownSeries level = shown(mllw, {0.0, 1.0, 0.5});
  const auto told = [&level](const view::ShownSeries& series) {
    return peak_against(series, level, std::nullopt).has_value() or
           peak_against(level, series, std::nullopt).has_value();
  };
  CHECK_FALSE(told(shown(discharge, {1.0, 2.0})));
  CHECK_FALSE(told(shown(mllw, {std::nullopt, std::nullopt})));
  // The largest of a difference is no peak, not even against another one.
  const Kind difference{.quantity = core::Quantity::difference};
  const view::ShownSeries residual =
      shown(difference, {0.1, -0.4}, t0, SeriesRole::residual);
  CHECK_FALSE(peak_against(residual, residual, std::nullopt).has_value());
}

TEST_CASE("The coarser of two steps says how well the time is known",
          "[view][peak_against]") {
  const auto every = [](std::chrono::minutes step) {
    core::TimeSeries series = must(core::TimeSeries::make(
        {t0, t0 + step, t0 + 2 * step},
        {mov::test::exports::sample(0.0), mov::test::exports::sample(1.0),
         mov::test::exports::sample(0.0)},
        mov::test::exports::meta_of(mllw)));
    return view::ShownSeries::make(std::move(series), SeriesRole::observed, 0);
  };
  CHECK(peak_against(every(6min), every(30min), std::nullopt) ==
        PeakComparison{
            PeakAgainst{.higher = 0.0, .later = -24min, .step = 30min}});
  CHECK(peak_against(shown(mllw, {1.0}), shown(mllw, {0.5}, t0 + 30min),
                     std::nullopt) ==
        PeakComparison{
            PeakAgainst{.higher = 0.5, .later = -30min, .step = 30min + 1ms}});
}

TEST_CASE("A peak is not told against a station without values there",
          "[view][peak_against][missed]") {
  const view::ShownSeries whole = shown(mllw, {0.0, 1.0, 2.0, 5.0, 2.0, 1.0});
  // It stops while the water rises.
  const view::ShownSeries stopped = shown(mllw, {0.0, 1.0, 1.5});
  CHECK(peak_against(whole, stopped, std::nullopt) ==
        PeakComparison{PeakMissed::by_other});
  CHECK(peak_against(stopped, whole, std::nullopt) ==
        PeakComparison{PeakMissed::by_one});
  CHECK(peak_against(whole,
                     shown(mllw, {0.0, 1.0, std::nullopt, std::nullopt, 1.5}),
                     std::nullopt) == PeakComparison{PeakMissed::by_other});
  // Two that stop together have both their values there.
  CHECK(peak_against(stopped, stopped, std::nullopt) ==
        PeakComparison{PeakAgainst{.higher = 0.0, .later = 0ms, .step = 1h}});
  // But in a time that goes on, both may have gone higher.
  CHECK(peak_against(stopped, stopped,
                     must(core::TimeRange::make(t0, t0 + 24h))) ==
        PeakComparison{PeakMissed::beside_gap});
  // Each fails at the other's peak.
  CHECK(peak_against(
            shown(mllw, {0.0, 3.0, 1.0, std::nullopt, std::nullopt, 0.0}),
            shown(mllw, {std::nullopt, std::nullopt, 1.0, 1.0, 3.0, 1.0}),
            std::nullopt) == PeakComparison{PeakMissed::by_both});
  // Only what it has of the time compared matters.
  const core::TimeRange early = must(core::TimeRange::make(t0, t0 + 2h + 1ms));
  CHECK(peak_against(whole, stopped, early) ==
        PeakComparison{PeakAgainst{.higher = 0.5, .later = 0ms, .step = 1h}});
}

TEST_CASE("The peak of an air pressure is its lowest value",
          "[view][peak_against]") {
  const Kind pressure{.quantity = core::Quantity::air_pressure,
                      .unit = core::PressureUnit::hectopascal};
  const view::ShownSeries deep =
      shown(pressure, {1012.0, 1000.0, 980.0, 1013.0});
  const view::ShownSeries shallow =
      shown(pressure, {1015.0, 990.0, 1011.0, 1010.0});
  CHECK(must(view::peak_of(deep, std::nullopt)) ==
        core::Extreme{.value = 980.0, .time = t0 + 2h});
  CHECK(peak_against(deep, shallow, std::nullopt) ==
        PeakComparison{PeakAgainst{.higher = -10.0, .later = 1h, .step = 1h}});
}

TEST_CASE("The time of a held peak is its middle, known to its length",
          "[view][peak_against]") {
  const auto every_six = [](const std::vector<double>& values) {
    const auto times =
        core::to_vector(std::views::iota(std::int64_t{0}, std::ssize(values)) |
                        std::views::transform([](std::int64_t i) -> core::Time {
                          return t0 + i * 6min;
                        }));
    return view::ShownSeries::make(
        must(core::TimeSeries::make(
            core::TimeAxis{times},
            core::to_vector(values |
                            std::views::transform(mov::test::exports::sample)),
            mov::test::exports::meta_of(mllw))),
        SeriesRole::observed, 0);
  };
  const view::ShownSeries held = every_six({0.0, 1.0, 1.0, 1.0, 1.0, 1.0, 0.0});
  const view::ShownSeries sharp =
      every_six({0.0, 0.25, 0.5, 1.0, 0.5, 0.25, 0.0});
  CHECK(
      peak_against(sharp, held, std::nullopt) ==
      PeakComparison{PeakAgainst{.higher = 0.0, .later = 0ms, .step = 24min}});
}

TEST_CASE("Two series moved alike compare as before", "[view][peak_against]") {
  const Values one{0.0, 1.0, 0.5, 0.25};
  const Values two{0.0, 0.5, 0.75, 1.5};
  const auto moved = [](Values values) {
    std::ranges::for_each(values, [](std::optional<double>& v) {
      v = v.transform([](double was) { return was + 0.5; });
    });
    return values;
  };
  CHECK(peak_against(shown(mllw, moved(one), t0 + 7h),
                     shown(mllw, moved(two), t0 + 7h), std::nullopt) ==
        peak_against(shown(mllw, one), shown(mllw, two), std::nullopt));
}

TEST_CASE("The days between daily values are no gaps",
          "[view][peak_against][missed]") {
  const auto daily = [](std::vector<double> values) {
    core::TimeAxis times;
    std::vector<core::Sample> samples;
    std::ranges::for_each(values, [&](double value) {
      times.push_back(t0 + std::chrono::days{times.size()});
      samples.push_back(mov::test::exports::sample(value));
    });
    return view::ShownSeries::make(
        must(core::TimeSeries::make(std::move(times), std::move(samples),
                                    mov::test::exports::meta_of(mllw))),
        SeriesRole::observed, 0);
  };
  CHECK(peak_against(daily({0.0, 3.0, 1.0, 0.0}), daily({0.0, 1.0, 2.0, 0.0}),
                     std::nullopt) ==
        PeakComparison{PeakAgainst{.higher = 1.0, .later = -24h, .step = 24h}});
}
