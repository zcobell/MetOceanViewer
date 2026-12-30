// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The digits of a value that is read by itself (mov/view/value_digits.hpp;
// docs/chart-design.md §7.2): never fewer than the data have, and none that
// arithmetic made.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/value_axis.hpp"
#include "mov/view/value_digits.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;
using view::FixedNotation;
using view::LabelNotation;
using view::ScientificNotation;
using view::ValueDigits;

constexpr double missing = std::numeric_limits<double>::quiet_NaN();

/// `values` an hour apart; NaN is Missing.
core::TimeSeries series(const std::vector<double>& values,
                        core::Unit unit = core::LengthUnit::meter,
                        core::Quantity quantity = core::Quantity::water_level) {
  const core::Time t0{std::chrono::sys_days{std::chrono::year{2026} / 10 / 1}};
  core::TimeAxis times;
  std::vector<core::Sample> samples;
  for (std::size_t i = 0; i < values.size(); ++i) {
    times.push_back(t0 + 1h * static_cast<int>(i));
    samples.push_back(core::finite_or_missing(values[i]));
  }
  auto made = core::TimeSeries::make(
      std::move(times), std::move(samples),
      core::SeriesMeta::make({.quantity = quantity, .unit = std::move(unit)}));
  REQUIRE(made.has_value());
  return *std::move(made);
}

ValueDigits digits(const std::vector<double>& values) {
  return view::digits_of(series(values));
}
constexpr ValueDigits read(int decimals) {
  return {.decimals = decimals, .computed = false};
}
constexpr ValueDigits computed(int decimals) {
  return {.decimals = decimals, .computed = true};
}

}  // namespace

TEST_CASE("a series has the decimals that its values are written with",
          "[view][value_digits]") {
  CHECK(digits({12.34, 12.5, 12.0}) == read(2));
  CHECK(digits({-0.046, 0.0}) == read(3));
  CHECK(digits({1200.0, 35.0}) == read(0));
  CHECK(digits({0.0}) == read(0));
  CHECK(digits({missing, 1.5, missing}) == read(1));
  CHECK(digits({}) == read(0));
  // Ten digits from the first of the largest one on.
  CHECK(digits({123456.789, 0.001}) == read(3));
  CHECK(digits({1.25e-13}) == read(15));
  CHECK(digits({1e300, 1.0}) == read(0));
}

TEST_CASE("what arithmetic leaves behind is not a digit",
          "[view][value_digits]") {
  REQUIRE(0.1 + 0.2 != 0.3);
  CHECK(digits({0.1 + 0.2}) == read(1));
  CHECK(digits({1234.56 - 1234.55, 1234.56}) == read(2));
  // One that has no last digit adds none, wherever it stands.
  CHECK(digits({1.0 / 3.0}) == computed(0));
  CHECK(digits({1.0 / 3.0, 12.34}) == computed(2));
  CHECK(digits({12.34, 1.0 / 3.0}) == computed(2));
}

TEST_CASE("values that came as floats have a float's digits",
          "[view][value_digits]") {
  const auto as_float = [](float value) { return static_cast<double>(value); };
  REQUIRE(as_float(12.34F) != 12.34);
  CHECK(digits({as_float(12.34F), as_float(0.5F)}) == read(2));
  CHECK(digits({as_float(-0.046F)}) == read(3));
  // One double among them, and they are doubles.
  CHECK(digits({as_float(12.34F), 12.34}) == computed(2));
  CHECK(digits({1e39}) == read(0));  // no float
}

TEST_CASE("a conversion keeps steps of the last decimal apart",
          "[view][value_digits]") {
  CHECK(view::scaled(read(2), 1.0) == read(2));
  CHECK(view::scaled(read(2), 0.3048) == read(3));        // ft to m
  CHECK(view::scaled(read(3), 1.0 / 0.3048) == read(3));  // m to ft
  CHECK(view::scaled(read(2), 1.0 / 0.3048) == read(2));
  // Powers of ten to the digit.
  CHECK(view::scaled(read(3), 1000.0) == read(0));
  CHECK(view::scaled(read(3), 0.001) == read(6));
  CHECK(view::scaled(read(0), 1000.0) == read(0));
  CHECK(view::scaled(computed(1), 0.1) == computed(2));

  CHECK(view::finer(read(2), read(3)) == read(3));
  CHECK(view::finer(computed(2), read(1)) == computed(2));
}

TEST_CASE("values are written with their decimals, computed ones by the range",
          "[view][value_digits]") {
  const core::ValueRange flood{.min = 1.0, .max = 23.0};
  // An axis that high tells whole numbers apart.
  REQUIRE(view::notation_over(flood) ==
          LabelNotation{FixedNotation{.decimals = 1}});
  CHECK(view::notation_of(read(2), flood) ==
        LabelNotation{FixedNotation{.decimals = 2}});
  CHECK(view::notation_of(read(0), flood) ==
        LabelNotation{FixedNotation{.decimals = 0}});
  CHECK(view::notation_of(computed(0), flood) ==
        LabelNotation{FixedNotation{.decimals = 1}});
  CHECK(view::notation_of(computed(2), flood) ==
        LabelNotation{FixedNotation{.decimals = 2}});
  CHECK(view::notation_of(read(1), std::nullopt) ==
        LabelNotation{FixedNotation{.decimals = 1}});
  // 1.25e-13 and 1.00e-14.
  CHECK(view::notation_of(read(15),
                          core::ValueRange{.min = 1e-14, .max = 1.25e-13}) ==
        LabelNotation{ScientificNotation{.exponent = -13, .significant = 3}});
  const core::ValueRange huge{.min = 0.0, .max = 1e300};
  CHECK(view::notation_of(read(0), huge) == view::notation_over(huge));
}

TEST_CASE("a shown series has the digits of its data in the unit shown",
          "[view][value_digits][series_display]") {
  const auto shown = [](core::Unit unit, core::UnitSystem system) {
    return view::display_series(
        {{.series = series({12.34, 1.0, 23.5}, std::move(unit)),
          .role = view::InputRole::other}},
        system);
  };
  const LabelNotation two = FixedNotation{.decimals = 2};
  const LabelNotation three = FixedNotation{.decimals = 3};
  // A gage height of 12.34 ft reads 12.34, in a flood too.
  CHECK(shown(core::LengthUnit::foot, core::UnitSystem::english)
            .series.at(0)
            .notation() == two);
  // Converted it is 3.761232 m, of which 3.761 are the data's.
  CHECK(shown(core::LengthUnit::foot, core::UnitSystem::metric)
            .series.at(0)
            .notation() == three);
  CHECK(shown(core::LengthUnit::meter, core::UnitSystem::english)
            .series.at(0)
            .notation() == two);
}

TEST_CASE("a residual has the digits of the finer of its pair",
          "[view][value_digits][series_display]") {
  const auto at_mllw = [](core::TimeSeries s) {
    auto shifted = std::move(s).assume_datum(core::VerticalDatum::mllw);
    REQUIRE(shifted.has_value());
    return *std::move(shifted);
  };
  const auto shown = view::display_series(
      {{.series = at_mllw(series({0.5, 0.75})),
        .role = view::InputRole::observed},
       {.series = at_mllw(series({0.254, 0.25}, core::LengthUnit::meter,
                                 core::Quantity::water_level_prediction)),
        .role = view::InputRole::predicted}},
      core::UnitSystem::metric);
  REQUIRE(shown.series.size() == 3);
  CHECK(shown.series[0].notation() ==
        LabelNotation{FixedNotation{.decimals = 2}});
  CHECK(shown.series[1].notation() ==
        LabelNotation{FixedNotation{.decimals = 3}});
  CHECK(shown.series[2].notation() ==
        LabelNotation{FixedNotation{.decimals = 3}});
}

TEST_CASE("a file's values are written to their unit's precision",
          "[view][value_digits]") {
  using core::LengthUnit;
  const auto written = [](const std::vector<double>& values,
                          const std::optional<core::Unit>& unit) {
    return view::file_digits(digits(values), unit);
  };
  REQUIRE(digits({1.934930585}) == read(9));
  CHECK(written({1.934930585}, LengthUnit::meter) == computed(3));
  CHECK(written({1.934930585}, LengthUnit::foot) == computed(2));
  CHECK(written({1.934930585}, std::nullopt) == computed(3));
  // A float has seven.
  CHECK(written({static_cast<double>(1.9349306F)}, LengthUnit::meter) ==
        computed(3));
  // A file with fewer keeps them.
  CHECK(written({1.93, 0.5}, LengthUnit::meter) == read(2));
  CHECK(written({1.935}, LengthUnit::meter) == read(3));
  CHECK(written({1.0 / 3.0, 0.5}, LengthUnit::meter) == computed(3));

  const auto notation = [&](const std::vector<double>& values) {
    return view::ShownSeries::make(series(values), view::SeriesRole::observed,
                                   0, written(values, LengthUnit::meter))
        .notation();
  };
  CHECK(notation({0.012345678, 1.934930585}) ==
        LabelNotation{FixedNotation{.decimals = 3}});
  // Values closer together than that are still told apart.
  const LabelNotation close = notation({1.934930585, 1.934990585});
  REQUIRE(std::holds_alternative<FixedNotation>(close));
  CHECK(std::get<FixedNotation>(close).decimals > 3);
}

TEST_CASE("every unit has its display precision", "[view][value_digits]") {
  const auto in = [](const char* unit) {
    return view::display_decimals(core::parse_unit(unit));
  };
  CHECK(in("m") == 3);
  CHECK(in("ft") == 2);
  CHECK(in("m s-1") == 2);
  CHECK(in("hPa") == 1);
  CHECK(in("Pa") == 0);
  CHECK(in("m H2O") == 3);
  CHECK(in("m3 s-1") == 2);
  CHECK(in("ft3 s-1") == 1);
  CHECK(in("mS cm-1") == 2);
  CHECK(in("degC") == 2);
  CHECK(in("degree") == 1);
  CHECK(view::display_decimals(std::nullopt) == 3);
}

TEST_CASE("a shift adds the digits of its amount and no others",
          "[view][value_digits]") {
  const auto meta = [](core::Quantity quantity, core::Unit unit) {
    return core::SeriesMeta::make(
        {.quantity = quantity, .unit = std::move(unit)});
  };
  const core::SeriesMeta level =
      meta(core::Quantity::water_level, core::LengthUnit::meter);
  const core::SeriesMeta wind =
      meta(core::Quantity::wind_speed, core::SpeedUnit::meter_per_second);
  const ValueDigits three{.decimals = 3, .computed = false};
  const auto after = [&three](const core::SeriesMeta& of,
                              core::ColumnShift by) {
    return view::adjusted_digits(three, of, {.shift = std::move(by)});
  };
  const auto raised = [](double by, core::LengthUnit unit) {
    return core::Raise{core::Length::in(by, unit)};
  };
  CHECK(view::adjusted_digits(three, level, {}) == three);
  CHECK(after(level, raised(0.12, core::LengthUnit::meter)) == three);
  CHECK(after(level, raised(0.1234, core::LengthUnit::meter)) ==
        ValueDigits{.decimals = 4, .computed = false});
  // A product has no last digit of its own.
  CHECK(view::adjusted_digits(three, level, {.scale = 1.05}) ==
        ValueDigits{.decimals = 3, .computed = true});
  CHECK(view::adjusted_digits(three, wind, {.scale = -0.01}) ==
        ValueDigits{.decimals = 5, .computed = true});
  CHECK(
      view::adjusted_digits(
          three, level,
          {.scale = 1.05, .shift = raised(0.1234, core::LengthUnit::meter)}) ==
      ValueDigits{.decimals = 4, .computed = true});
  // 0.4 ft is 0.12192 m: a tenth of a foot needs two decimals of a metre.
  CHECK(after(level, raised(0.4, core::LengthUnit::foot)) == three);
  CHECK(after(wind, core::PlainOffset{
                        .by = 1.25,
                        .unit = core::SpeedUnit::meter_per_second}) == three);
}
