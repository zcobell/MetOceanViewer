// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// ObsVsModel, the matched times and the measures. The expected measures are
// golden.py's (tests/fixtures/core/skill), exact but for the last rounding.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <fstream>
#include <optional>
#include <random>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "golden_fixture.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"
#include "series_ops_helpers.hpp"
#include "skill_helpers.hpp"
#include "test_helpers.hpp"

namespace core = mov::core;
using core::ComparisonErrc;
using core::Dry;
using core::GenericQuantity;
using core::LengthUnit;
using core::longest_filled_step;
using core::Matched;
using core::MatchedValue;
using core::MatchError;
using core::Missing;
using core::NonFiniteMoments;
using core::ObsVsModel;
using core::PressureUnit;
using core::Quantity;
using core::QuantityId;
using core::Sample;
using core::SeriesMeta;
using core::Skill;
using core::SpeedUnit;
using core::StepTooLong;
using core::TemperatureUnit;
using core::Time;
using core::TimeRange;
using core::TimeSeries;
using core::TooFewTimes;
using core::Unit;
using core::VerticalDatum;
using mov::test::at_minute;
using mov::test::at_ms;
using mov::test::level_meta;
using mov::test::make_series;
using mov::test::minutes_between;
using mov::test::navd_meters;
using mov::test::near;
using mov::test::near_abs;
using mov::test::pair_in;
using mov::test::pair_of;
using mov::test::val;
using std::chrono::milliseconds;

namespace {

const TimeRange whole = TimeRange::make(at_ms(0), at_ms(1'000'000'000)).value();

SeriesMeta meta_of(QuantityId quantity, std::optional<Unit> unit) {
  return SeriesMeta::make(
      {.quantity = std::move(quantity), .unit = std::move(unit)});
}

// One series of a golden case (golden.py documents the format).
TimeSeries read_series(const std::string& name, const std::string& which,
                       SeriesMeta meta) {
  std::ifstream file{mov::test::fixture("core/skill/" + name + ".csv")};
  REQUIRE(file.is_open());
  core::TimeAxis times;
  std::vector<Sample> samples;
  for (std::string line; std::getline(file, line);) {
    const auto fields = mov::test::split(line, ',');
    REQUIRE(fields.size() == 3);
    if (fields[0] != which) {
      continue;
    }
    times.push_back(at_ms(std::stoll(fields[1])));
    samples.push_back(fields[2] == "missing" ? Sample{Missing{}}
                      : fields[2] == "dry"
                          ? Sample{Dry{}}
                          : val(mov::test::parse_number(fields[2])));
  }
  return make_series(std::move(times), std::move(samples), std::move(meta));
}

Matched must_match(const ObsVsModel& pair, const TimeRange& asked = whole) {
  auto m = matched(pair, asked);
  REQUIRE(m.has_value());
  return *std::move(m);
}

std::size_t match_count(const ObsVsModel& pair) {
  const Matched m = must_match(pair);
  return m.values().size();
}

Skill must_measure(const Matched& m) {
  auto s = skill(m);
  REQUIRE(s.has_value());
  return *std::move(s);
}

// Relative 1e-12, or absolute for a measure that is 0 or nearly.
void check_measure(const std::optional<double>& found,
                   const std::optional<double>& expected) {
  REQUIRE(found.has_value() == expected.has_value());
  if (found and expected) {
    CHECK((near(*found, *expected) or near_abs(*found, *expected, 1e-12)));
  }
}

void check_golden(const std::string& name, const SeriesMeta& observed,
                  const SeriesMeta& modeled) {
  INFO(name);
  const mov::test::Golden golden{"core/skill", name};
  const Matched m = must_match(pair_of(read_series(name, "observed", observed),
                                       read_series(name, "modeled", modeled)));
  CHECK(m.values().size() == golden.count("n"));
  const Skill s = must_measure(m);
  CHECK(std::optional{s.unit} == observed.unit());
  check_measure(s.bias, golden.maybe_number("bias"));
  check_measure(s.rmse, golden.maybe_number("rmse"));
  check_measure(s.r_squared, golden.maybe_number("r2"));
  check_measure(s.willmott, golden.maybe_number("willmott"));
  check_measure(s.nash_sutcliffe, golden.maybe_number("nash_sutcliffe"));
  check_measure(s.scatter_index, golden.maybe_number("scatter_index"));
}

TimeSeries hourly(std::vector<Sample> samples, SeriesMeta meta) {
  core::TimeAxis times(samples.size());
  std::ranges::generate(
      times, [h = 0]() mutable { return at_minute(60 * std::int64_t{h++}); });
  return make_series(std::move(times), std::move(samples), std::move(meta));
}

std::optional<ComparisonErrc> refusal(const SeriesMeta& observed,
                                      const SeriesMeta& modeled) {
  const auto answer = comparable(observed, modeled);
  return answer ? std::nullopt : std::optional{answer.error()};
}

}  // namespace

// ---- golden measures --------------------------------------------------------

TEST_CASE("golden: a gauge with missing and dry samples, an hourly run",
          "[core][skill][golden]") {
  check_golden("surge_m", navd_meters(), navd_meters());
}

TEST_CASE("golden: a gauge in feet meets a run in meters, 3600.1 s apart",
          "[core][skill][golden]") {
  check_golden("surge_ft", level_meta(LengthUnit::foot, VerticalDatum::navd88),
               navd_meters());
}

TEST_CASE("golden: wave heights have a scatter index",
          "[core][skill][golden]") {
  const SeriesMeta waves = meta_of(Quantity::wave_height, LengthUnit::meter);
  check_golden("waves", waves, waves);
}

TEST_CASE("golden: a bias in degrees Fahrenheit is a difference",
          "[core][skill][golden]") {
  check_golden(
      "temperature",
      meta_of(Quantity::water_temperature, TemperatureUnit::fahrenheit),
      meta_of(Quantity::water_temperature, TemperatureUnit::celsius));
}

TEST_CASE("golden: n of 2 and 3, constant series, the limit of a step",
          "[core][skill][golden]") {
  const std::string name =
      GENERATE("two_times", "three_times", "constant_observed",
               "constant_modeled", "both_constant", "step_limit");
  check_golden(name, navd_meters(), navd_meters());
}

// ---- what can be compared ---------------------------------------------------

TEST_CASE("ObsVsModel has both series in the unit asked for", "[core][skill]") {
  const auto feet = level_meta(LengthUnit::foot, VerticalDatum::navd88);
  const ObsVsModel pair =
      pair_in(hourly({val(1.0)}, navd_meters()),
              hourly({val(1.0), Sample{Dry{}}}, feet), LengthUnit::inch);
  CHECK(pair.unit() == Unit{LengthUnit::inch});
  CHECK(pair.observed().meta() ==
        level_meta(LengthUnit::inch, VerticalDatum::navd88));
  CHECK(pair.modeled().meta() == pair.observed().meta());
  CHECK(near(pair.observed().samples()[0].value().value_or(0.0), 1.0 / 0.0254));
  CHECK(near(pair.modeled().samples()[0].value().value_or(0.0), 12.0));
  CHECK(pair.modeled().samples()[1].is_dry());
}

TEST_CASE("ObsVsModel::make refuses as comparable does, and a unit of its own",
          "[core][skill]") {
  const auto made = [](const SeriesMeta& modeled, const Unit& in) {
    return ObsVsModel::make({.observed = hourly({val(1.0)}, navd_meters()),
                             .modeled = hourly({val(1.0)}, modeled)},
                            in);
  };
  CHECK(made(navd_meters(), LengthUnit::foot).has_value());
  CHECK(made(level_meta(LengthUnit::meter, VerticalDatum::mllw),
             LengthUnit::foot) ==
        std::unexpected{ComparisonErrc::datums_differ});
  // The metadata is looked at first.
  CHECK(made(level_meta(LengthUnit::meter, VerticalDatum::mllw),
             PressureUnit::hectopascal) ==
        std::unexpected{ComparisonErrc::datums_differ});
  CHECK(made(navd_meters(), PressureUnit::hectopascal) ==
        std::unexpected{ComparisonErrc::requested_unit_incompatible});
}

TEST_CASE("a bias of temperatures is worked out in the unit shown",
          "[core][skill]") {
  // 1 degree Celsius warmer is 1.8 degrees Fahrenheit warmer, not 33.8.
  const auto celsius =
      meta_of(Quantity::water_temperature, TemperatureUnit::celsius);
  const TimeSeries observed = hourly({val(20.0), val(22.0)}, celsius);
  const TimeSeries modeled = hourly({val(21.0), val(23.0)}, celsius);
  const Skill shown = must_measure(
      must_match(pair_in(observed, modeled, TemperatureUnit::fahrenheit)));
  CHECK(shown.unit == Unit{TemperatureUnit::fahrenheit});
  CHECK(near(shown.bias, 1.8));
  CHECK(near(shown.rmse, 1.8));
}

TEST_CASE("comparable refuses what has no comparison", "[core][skill]") {
  const Unit meter = LengthUnit::meter;
  const auto level = [&](std::optional<VerticalDatum> d) {
    return level_meta(meter, d);
  };
  const SeriesMeta wind =
      meta_of(Quantity::wind_speed, SpeedUnit::meter_per_second);
  SECTION("another quantity") {
    CHECK(refusal(wind, navd_meters()) == ComparisonErrc::quantities_differ);
    // A gust is drawn on the wind speed's axis, and is not one.
    CHECK(refusal(meta_of(Quantity::wind_gust, SpeedUnit::meter_per_second),
                  wind) == ComparisonErrc::quantities_differ);
    // A file's `value` until the user says what it is.
    CHECK(refusal(navd_meters(), level_meta(meter, VerticalDatum::navd88, "v",
                                            GenericQuantity::value())) ==
          ComparisonErrc::quantities_differ);
  }
  SECTION("the predicted tide is compared with, and is no model") {
    const SeriesMeta tide = level_meta(meter, VerticalDatum::navd88, "tide",
                                       Quantity::water_level_prediction);
    CHECK(refusal(tide, navd_meters()) == std::nullopt);
    CHECK(refusal(tide, level(VerticalDatum::mllw)) ==
          ComparisonErrc::datums_differ);
    CHECK(refusal(navd_meters(), tide) == ComparisonErrc::quantities_differ);
    CHECK(refusal(tide, wind) == ComparisonErrc::quantities_differ);
  }
  SECTION("directions, by quantity or by unit") {
    const SeriesMeta from = meta_of(Quantity::wind_direction, core::degree());
    CHECK(refusal(from, from) == ComparisonErrc::direction);
    const SeriesMeta unstated = meta_of(Quantity::wave_direction, std::nullopt);
    CHECK(refusal(unstated, unstated) == ComparisonErrc::direction);
    const SeriesMeta toward = meta_of(GenericQuantity::value(), core::degree());
    CHECK(refusal(toward, toward) == ComparisonErrc::direction);
  }
  SECTION("units") {
    const SeriesMeta none = meta_of(Quantity::wind_speed, std::nullopt);
    CHECK(refusal(none, none) == ComparisonErrc::observed_unit_unknown);
    CHECK(refusal(wind, none) == ComparisonErrc::modeled_unit_unknown);
    CHECK(refusal(wind, meta_of(Quantity::wind_speed, meter)) ==
          ComparisonErrc::units_incompatible);
  }
  SECTION("datums") {
    CHECK(refusal(level(std::nullopt), level(std::nullopt)) ==
          ComparisonErrc::observed_datum_unknown);
    CHECK(refusal(navd_meters(), level(std::nullopt)) ==
          ComparisonErrc::modeled_datum_unknown);
    CHECK(refusal(level(VerticalDatum::mllw), navd_meters()) ==
          ComparisonErrc::datums_differ);
    // A station's own zero, also when both say so: they are two stations.
    CHECK(refusal(level(VerticalDatum::stnd), navd_meters()) ==
          ComparisonErrc::observed_station_zero);
    CHECK(refusal(navd_meters(), level(VerticalDatum::stnd)) ==
          ComparisonErrc::modeled_station_zero);
    CHECK(refusal(level(VerticalDatum::stnd), level(VerticalDatum::stnd)) ==
          ComparisonErrc::observed_station_zero);
    CHECK(refusal(level(VerticalDatum::cd), level(VerticalDatum::cd)) ==
          ComparisonErrc::observed_station_zero);
    CHECK_FALSE(refusal(level(VerticalDatum::nhn), level(VerticalDatum::nhn)));
    // Two datums of one country are two.
    CHECK(refusal(level(VerticalDatum::nhn), level(VerticalDatum::nn)) ==
          ComparisonErrc::datums_differ);
  }
  SECTION("a quantity without datums needs none") {
    CHECK(refusal(wind, wind) == std::nullopt);
  }
}

// ---- the time compared ------------------------------------------------------

TEST_CASE("time_compared is the range asked for, cut to the run",
          "[core][skill]") {
  const ObsVsModel pair =
      pair_of(hourly({val(1.0)}, navd_meters()),
              hourly({Sample{Missing{}}, val(1.0), val(2.0)}, navd_meters()));
  const auto cut = [&pair](std::int64_t first, std::int64_t end) {
    return time_compared(pair, minutes_between(first, end));
  };
  const Time after_last = at_minute(120) + milliseconds{1};
  CHECK(cut(-500, 900) == TimeRange::make(at_minute(0), after_last).value());
  CHECK(cut(30, 90) == minutes_between(30, 90));
  CHECK(cut(30, 120) == minutes_between(30, 120));  // the end is not in it
  CHECK(cut(120, 121) == TimeRange::make(at_minute(120), after_last).value());
  CHECK(cut(121, 900) == std::nullopt);
  CHECK(cut(-500, 0) == std::nullopt);
  CHECK(time_compared(pair_of(hourly({val(1.0)}, navd_meters()),
                              hourly({}, navd_meters())),
                      whole) == std::nullopt);
}

TEST_CASE("time_compared of a run at the end of the time line",
          "[core][skill]") {
  const auto run = make_series({Time::min(), Time::max()}, {val(1.0), val(2.0)},
                               navd_meters());
  const TimeRange all = TimeRange::make(Time::min(), Time::max()).value();
  const ObsVsModel pair = pair_of(run, run);
  CHECK(time_compared(pair, all) == all);
  // One step longer than milliseconds count.
  CHECK(matched(pair, all) ==
        std::unexpected{MatchError{TooFewTimes{.matched = 1}}});
  CHECK(std::holds_alternative<core::PeakWithheld>(peaks(pair, all)));
}

// ---- matched times ----------------------------------------------------------

TEST_CASE("a common time takes the model's own value",
          "[core][skill][matched]") {
  // 0.1 and 0.7 have no exact lerp; the value itself comes back bit for bit.
  const Matched m =
      must_match(pair_of(hourly({val(1.0), val(2.0)}, navd_meters()),
                         hourly({val(0.1), val(0.7)}, navd_meters())));
  CHECK(std::ranges::equal(
      m.values(),
      std::array{
          MatchedValue{.time = at_minute(0), .observed = 1.0, .modeled = 0.1},
          MatchedValue{
              .time = at_minute(60), .observed = 2.0, .modeled = 0.7}}));
  CHECK(m.unit() == Unit{LengthUnit::meter});
  CHECK(m.quantity() == QuantityId{Quantity::water_level});
}

TEST_CASE("only observations in the time compared are matched",
          "[core][skill][matched]") {
  const ObsVsModel pair =
      pair_of(make_series({at_minute(-6), at_minute(30), at_minute(54),
                           at_minute(60), at_minute(66)},
                          {val(0.0), val(1.0), val(2.0), val(3.0), val(4.0)},
                          navd_meters()),
              hourly({val(0.0), val(1.0), val(2.0)}, navd_meters()));
  // The run's values at 0 and 60 lie outside and still serve 30 and 54.
  const Matched m = must_match(pair, minutes_between(20, 60));
  REQUIRE(m.values().size() == 2);
  CHECK(m.values()[0].modeled == 0.5);
  CHECK(near(m.values()[1].modeled, 0.9));
  CHECK(match_count(pair) == 4);  // before the run: none
  // Cutting the range to the run first changes nothing.
  const TimeRange before = minutes_between(-60, 70);
  CHECK(matched(pair, before) ==
        matched(pair, mov::test::must(time_compared(pair, before))));
}

TEST_CASE("fewer than two matched times say why", "[core][skill][matched]") {
  const auto error = [](const TimeSeries& observed, const TimeSeries& modeled) {
    const auto m = matched(pair_of(observed, modeled), whole);
    REQUIRE(not m.has_value());
    return m.error();
  };
  const auto every = [](std::int64_t step_minutes) {
    return make_series(
        {at_minute(0), at_minute(step_minutes), at_minute(3 * step_minutes)},
        {val(0.0), val(1.0), val(2.0)}, navd_meters());
  };
  const auto gauge = [](std::vector<std::int64_t> at) {
    core::TimeAxis times(at.size());
    std::ranges::transform(at, times.begin(), at_minute);
    return make_series(std::move(times), std::vector<Sample>(at.size(), val(1)),
                       navd_meters());
  };
  // 3 h and 6 h apart: the shorter one, where an observation stands in both.
  CHECK(error(gauge({30, 60, 400}), every(180)) ==
        MatchError{StepTooLong{.step = std::chrono::hours{3}}});
  // One common time does not make the step short.
  CHECK(error(gauge({0, 30, 60}), every(180)) ==
        MatchError{StepTooLong{.step = std::chrono::hours{3}}});
  // The step is long, but the gauge was silent.
  CHECK(error(gauge({}), every(180)) == MatchError{TooFewTimes{.matched = 0}});
  CHECK(error(gauge({5000, 6000}), every(180)) ==
        MatchError{TooFewTimes{.matched = 0}});
  CHECK(error(gauge({30, 5000}), every(60)) ==
        MatchError{TooFewTimes{.matched = 1}});
  // At common times a run of any step is matched.
  CHECK(match_count(pair_of(gauge({0, 30, 180}), every(180))) == 2);
}

namespace {

// The matching as it reads in the design: every observation against every
// pair of neighbors.
std::vector<MatchedValue> brute_match(const TimeSeries& observed,
                                      const TimeSeries& modeled) {
  std::vector<MatchedValue> out;
  for (const core::Point& o : observed.points()) {
    const auto value = o.sample.value();
    if (not value) {
      continue;
    }
    for (std::size_t i = 0; i < modeled.size(); ++i) {
      const Time t1 = modeled.times()[i];
      const auto v1 = modeled.samples()[i].value();
      if (t1 == o.time and v1) {
        out.push_back({.time = o.time, .observed = *value, .modeled = *v1});
      }
      if (i == 0 or not(modeled.times()[i - 1] < o.time and o.time < t1)) {
        continue;
      }
      const Time t0 = modeled.times()[i - 1];
      const auto v0 = modeled.samples()[i - 1].value();
      if (v0 and v1 and t1 - t0 <= longest_filled_step) {
        const double part = static_cast<double>((o.time - t0).count()) /
                            static_cast<double>((t1 - t0).count());
        out.push_back({.time = o.time,
                       .observed = *value,
                       .modeled = std::lerp(*v0, *v1, part)});
      }
    }
  }
  return out;
}

// Steps drawn from around the limit and from a gauge's: some equal times.
TimeSeries random_series(std::mt19937& rng, std::size_t n) {
  constexpr std::array<std::int64_t, 6> steps{360'000,   1'800'000, 3'600'000,
                                              3'660'000, 3'660'001, 7'200'000};
  std::uniform_int_distribution<std::size_t> step{0, steps.size() - 1};
  std::vector<core::Point> rows = mov::test::random_rows(rng, n);
  std::int64_t t = 0;
  for (core::Point& row : rows) {
    row.time = at_ms(t);
    t += steps.at(step(rng));
  }
  return mov::test::series_of_rows(rows, navd_meters());
}

}  // namespace

TEST_CASE("misfit is the model less each observation, and breaks at a gap",
          "[core][skill][misfit]") {
  const ObsVsModel pair = pair_of(
      make_series({at_minute(-30), at_minute(0), at_minute(30), at_minute(40),
                   at_minute(50), at_minute(90), at_minute(150)},
                  {val(9.0), val(1.0), val(1.0), Sample{Missing{}},
                   Sample{Dry{}}, val(1.0), val(1.0)},
                  navd_meters()),
      hourly({val(1.5), val(2.5), Sample{Missing{}}, val(1.25)},
             navd_meters()));
  const auto line = misfit(pair, whole);
  REQUIRE(line.has_value());
  // Before the run nothing is asked for; at 90 and 150 the run has a hole.
  CHECK(std::ranges::equal(
      line->times(), std::array{at_minute(0), at_minute(30), at_minute(40),
                                at_minute(50), at_minute(90), at_minute(150)}));
  CHECK(std::ranges::equal(
      line->samples(),
      std::array{val(0.5), val(1.0), Sample{Missing{}}, Sample{Dry{}},
                 Sample{Missing{}}, Sample{Missing{}}}));
  CHECK(line->meta().quantity() == QuantityId{Quantity::difference});
  CHECK(line->meta().unit() == Unit{LengthUnit::meter});
  CHECK_FALSE(line->meta().datum());

  SECTION("an observation without a model value is Missing, not left out") {
    const auto early = misfit(pair, minutes_between(-60, 31));
    REQUIRE(early.has_value());
    CHECK(std::ranges::equal(
        early->samples(), std::array{Sample{Missing{}}, val(0.5), val(1.0)}));
  }
  SECTION("its values are those of the matched times") {
    const Matched m = must_match(pair);
    CHECK(std::ranges::equal(
        m.values() | std::views::transform([](const MatchedValue& v) {
          return val(v.modeled - v.observed);
        }),
        line->samples() | std::views::filter(&Sample::is_value)));
  }
  SECTION("fewer than two say why, as matched does") {
    const TimeRange one = minutes_between(0, 30);
    CHECK(misfit(pair, one) ==
          std::unexpected{MatchError{TooFewTimes{.matched = 1}}});
  }
}

TEST_CASE("misfit is worked out in the pair's unit and names its two sides",
          "[core][skill][misfit]") {
  const auto celsius = [](const char* label) {
    return SeriesMeta::make({.quantity = Quantity::water_temperature,
                             .label = label,
                             .unit = TemperatureUnit::celsius});
  };
  const auto line =
      misfit(pair_in(hourly({val(10.0), val(20.0)}, celsius("Gauge")),
                     hourly({val(11.0), val(21.0)}, celsius("Run")),
                     TemperatureUnit::fahrenheit),
             whole);
  REQUIRE(line.has_value());
  REQUIRE(line->size() == 2);
  // A degree Celsius more is 1.8 Fahrenheit more, not 33.8.
  CHECK(near_abs(mov::test::must(line->samples()[0].value()), 1.8, 1e-12));
  CHECK(line->meta().label() == "Run \u2212 Gauge");
}

TEST_CASE("matched agrees with a brute-force join, at the hour's limit",
          "[core][skill][matched]") {
  std::mt19937 rng = mov::test::fixed_rng();
  for (int trial = 0; trial < 100; ++trial) {
    CAPTURE(trial);
    const TimeSeries observed = random_series(rng, 80);
    const TimeSeries modeled = random_series(rng, 60);
    const Matched m = must_match(pair_of(observed, modeled));
    CHECK(std::ranges::equal(m.values(), brute_match(observed, modeled)));
  }
}

// ---- measures ---------------------------------------------------------------

// ---- the same times for several runs ----------------------------------------

TEST_CASE("The peak of the air pressure alone is its lowest value",
          "[core][skill][common]") {
  CHECK(core::peak_is_lowest(Quantity::air_pressure));
  CHECK_FALSE(core::peak_is_lowest(Quantity::water_level));
  CHECK_FALSE(core::peak_is_lowest(Quantity::wind_speed));
}

TEST_CASE("common_times has the times of every matched run",
          "[core][skill][common]") {
  const core::TimeSeries gauge =
      hourly({val(1.0), val(2.0), val(3.0), val(4.0), val(5.0)}, navd_meters());
  const auto of = [&gauge](std::vector<Sample> run) {
    return must_match(pair_of(gauge, hourly(std::move(run), navd_meters())));
  };
  const Matched whole_time =
      of({val(1.0), val(2.0), val(3.0), val(4.0), val(5.0)});
  const Matched early = of({val(1.5), val(2.5), val(3.5)});
  const Matched broken = of({val(0.0), Missing{}, val(2.0), val(3.0)});

  CHECK(core::common_times({}).empty());
  CHECK(core::common_times(std::array{early}) ==
        std::vector{at_minute(0), at_minute(60), at_minute(120)});
  CHECK(core::common_times(std::array{whole_time, early, broken}) ==
        std::vector{at_minute(0), at_minute(120)});
}

TEST_CASE("at_times keeps the matched values of these times alone",
          "[core][skill][common]") {
  const Matched m = must_match(
      pair_of(hourly({val(1.0), val(2.0), val(3.0)}, navd_meters()),
              hourly({val(1.5), val(2.0), val(2.0)}, navd_meters())));

  // One that `m` has not is left out.
  const auto two = core::at_times(
      m, std::array{at_minute(0), at_minute(30), at_minute(120)});
  REQUIRE(two.has_value());
  CHECK(std::ranges::equal(
      two->values(),
      std::array{
          MatchedValue{.time = at_minute(0), .observed = 1.0, .modeled = 1.5},
          MatchedValue{
              .time = at_minute(120), .observed = 3.0, .modeled = 2.0}}));
  CHECK(two->unit() == m.unit());
  CHECK(two->quantity() == m.quantity());
  CHECK(must_measure(*two).bias == -0.25);

  CHECK(core::at_times(m, std::array{at_minute(60)}) ==
        std::unexpected{TooFewTimes{.matched = 1}});
  CHECK(core::at_times(m, {}) == std::unexpected{TooFewTimes{.matched = 0}});
}

TEST_CASE("skill: a perfect model", "[core][skill]") {
  const TimeSeries s =
      hourly({val(0.1), val(0.7), val(-0.3), val(1.9)}, navd_meters());
  const Skill k = must_measure(must_match(pair_of(s, s)));
  CHECK(k.bias == 0.0);
  CHECK(k.rmse == 0.0);
  CHECK(near(k.r_squared.value_or(0.0), 1.0));
  CHECK(k.willmott == std::optional{1.0});
  CHECK(k.nash_sutcliffe == std::optional{1.0});
}

TEST_CASE("skill: the scatter index is for waves, periods and speeds",
          "[core][skill]") {
  const auto index_of = [](const SeriesMeta& meta, double shift) {
    const auto values = [shift](double by) {
      return std::vector<Sample>{val(1.0 + shift + by), val(2.0 + shift + by)};
    };
    return must_measure(must_match(pair_of(hourly(values(0.0), meta),
                                           hourly(values(0.75), meta))))
        .scatter_index;
  };
  const Unit second = mov::test::unit_of("s");
  const Unit mps = SpeedUnit::meter_per_second;
  const auto generic = [mps](std::string_view token) {
    return meta_of(mov::test::must(GenericQuantity::parse(
                       {.token = token, .standard_name = "sea_water_speed"})),
                   mps);
  };
  for (const auto& meta :
       {meta_of(Quantity::wave_height, LengthUnit::meter),
        meta_of(Quantity::wave_period_dominant, second),
        meta_of(Quantity::wave_period_average, second),
        meta_of(Quantity::wind_speed, mps), meta_of(Quantity::wind_gust, mps),
        generic("current_speed")}) {
    CHECK(index_of(meta, 0.0) == std::optional{0.5});
    CHECK(index_of(meta, -1.5) == std::nullopt);  // the mean is 0
    CHECK(index_of(meta, -9.0) == std::nullopt);
  }
  for (const auto& meta :
       {navd_meters(), meta_of(Quantity::wind_u, mps),
        meta_of(Quantity::air_pressure, PressureUnit::hectopascal),
        generic("usgs_00055")}) {
    CHECK(index_of(meta, 0.0) == std::nullopt);
  }
}

TEST_CASE("skill: sums that overflow give no measure", "[core][skill]") {
  const auto measured = [](double observed, double modeled) {
    return skill(
        must_match(pair_of(hourly({val(observed), val(0.0)}, navd_meters()),
                           hourly({val(modeled), val(0.0)}, navd_meters()))));
  };
  CHECK(measured(1e200, 1.0) == std::unexpected{NonFiniteMoments{}});
  CHECK(measured(1.0, -1e200) == std::unexpected{NonFiniteMoments{}});
  // The sums are finite, one quotient is not: only that measure is missing.
  const auto s = measured(1e-160, 1e150);
  REQUIRE(s.has_value());
  CHECK(s->nash_sutcliffe == std::nullopt);
  CHECK(s->willmott.has_value());
}
