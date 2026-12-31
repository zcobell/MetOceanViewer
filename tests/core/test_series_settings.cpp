// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// core::SeriesSettings and adjusted (mov/core/series_settings.hpp): what the
// user states of a file's series and how they are moved.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <chrono>
#include <expected>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/datum_shift.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"

namespace core = mov::core;
using namespace std::chrono_literals;
using Catch::Matchers::WithinAbs;
using mov::test::must;
using Fault = core::SettingsFault;

namespace {

constexpr double infinite = std::numeric_limits<double>::infinity();

core::SeriesMeta meta(core::QuantityId quantity,
                      std::optional<core::Unit> unit = std::nullopt,
                      std::optional<core::VerticalDatum> datum = std::nullopt) {
  auto made = core::SeriesMeta::make({.quantity = std::move(quantity),
                                      .label = "run",
                                      .unit = std::move(unit)});
  return datum ? made.assume_datum(*datum).value() : made;
}

const core::SeriesMeta level =
    meta(core::Quantity::water_level, core::LengthUnit::meter,
         core::VerticalDatum::navd88);
const core::SeriesMeta level_without_datum =
    meta(core::Quantity::water_level, core::LengthUnit::meter);
const core::SeriesMeta wind =
    meta(core::Quantity::wind_speed, core::SpeedUnit::meter_per_second);
/// What an IMEDS or a v4 file calls its series.
const core::SeriesMeta unnamed = meta(core::GenericQuantity::value());

core::Length meters(double m) {
  return core::Length::in(m, core::LengthUnit::meter);
}
core::ColumnSettings moved(core::ColumnShift by) {
  return {.shift = std::move(by)};
}
/// Of `wind`.
core::ColumnShift faster(double by) {
  return core::PlainOffset{.by = by, .unit = core::SpeedUnit::meter_per_second};
}

/// What make says of one column with `settings`.
std::optional<Fault> fault(const core::SeriesMeta& of,
                           core::ColumnSettings settings) {
  const std::vector schema{of};
  const auto made =
      core::SeriesSettings::make(schema, {.columns = {std::move(settings)}});
  if (made) {
    return std::nullopt;
  }
  CHECK(made.error().column == core::ColumnIndex{0});
  return made.error().fault;
}

core::TimeSeries series(const core::SeriesMeta& of) {
  return core::TimeSeries::make(
             {core::Time{0h}, core::Time{1h}, core::Time{2h}},
             {must(core::Sample::of(1.0)), core::Sample{},
              must(core::Sample::of(-2.5))},
             of)
      .value();
}

core::SeriesSettings settings_of(const core::SeriesMeta& of,
                                 core::ColumnSettings column,
                                 std::chrono::milliseconds later = 0ms) {
  const std::vector schema{of};
  return core::SeriesSettings::make(
             schema, {.later = later, .columns = {std::move(column)}})
      .value();
}

core::TimeSeries apply(const core::SeriesMeta& of, core::ColumnSettings column,
                       std::chrono::milliseconds later = 0ms) {
  return core::adjusted(series(of), settings_of(of, std::move(column), later),
                        core::ColumnIndex{0})
      .value();
}

}  // namespace

TEST_CASE("settings that change nothing fit any file", "[core][settings]") {
  const std::vector schema{level, wind, unnamed};
  const auto plain = core::SeriesSettings::as_read(schema);
  CHECK(plain.columns().size() == 3);
  CHECK(plain.later() == 0ms);
  CHECK(core::SeriesSettings::make(schema, plain.fields()) == plain);
  // Equal settings are equal however they were made: a display's identity.
  CHECK(plain == core::SeriesSettings::as_read(schema));
}

TEST_CASE("there is a ColumnSettings for each column", "[core][settings]") {
  const std::vector schema{level, wind};
  const auto made = core::SeriesSettings::make(schema, {.columns = {{}}});
  REQUIRE_FALSE(made.has_value());
  CHECK(made.error() == core::SettingsError{.fault = Fault::column_count});
}

TEST_CASE("a statement must not contradict the file", "[core][settings]") {
  CHECK(fault(level, {.stated = {.quantity = core::Quantity::wind_speed}}) ==
        Fault::quantity_known);
  CHECK(fault(level, {.stated = {.unit = core::LengthUnit::foot}}) ==
        Fault::unit_known);
  CHECK(fault(level, {.stated = {.datum = core::VerticalDatum::msl}}) ==
        Fault::datum_known);
}

// Settings outlive a reader that learns to read more of the same file.
TEST_CASE("a statement of what the file says too is none", "[core][settings]") {
  const std::vector schema{level, wind};
  const core::ColumnSettings raised = moved(core::Raise{.by = meters(0.5)});
  core::ColumnSettings same = raised;
  same.stated = {.quantity = core::Quantity::water_level,
                 .unit = core::LengthUnit::meter,
                 .datum = core::VerticalDatum::navd88};
  const auto made = core::SeriesSettings::make(schema, {.columns = {same, {}}});
  REQUIRE(made.has_value());
  CHECK(made == core::SeriesSettings::make(schema, {.columns = {raised, {}}}));
  CHECK(made->column(core::ColumnIndex{0}).stated == core::ColumnStatement{});

  // Only what is the same: the rest is held against the file.
  same.stated.unit = core::LengthUnit::foot;
  CHECK(fault(level, same) == Fault::unit_known);
}

TEST_CASE("a statement adds what the file leaves out", "[core][settings]") {
  CHECK_FALSE(
      fault(unnamed, {.stated = {.quantity = core::Quantity::water_level,
                                 .unit = core::LengthUnit::foot,
                                 .datum = core::VerticalDatum::mllw}}));
  CHECK_FALSE(fault(unnamed, {.stated = {.datum = core::VerticalDatum::msl}}));
  CHECK_FALSE(fault(unnamed, {.stated = {.unit = core::SpeedUnit::knot}}));
  CHECK_FALSE(fault(unnamed, {.stated = {.unit = core::LengthUnit::foot,
                                         .datum = core::VerticalDatum::msl}}));
}

TEST_CASE("the parts of a statement must go together", "[core][settings]") {
  CHECK(fault(unnamed, {.stated = {.quantity = core::Quantity::water_level,
                                   .unit = core::SpeedUnit::knot}}) ==
        Fault::unit_of_another_kind);
  CHECK(fault(meta(core::GenericQuantity::value(), core::LengthUnit::meter),
              {.stated = {.quantity = core::Quantity::air_temperature}}) ==
        Fault::unit_of_another_kind);
  CHECK(fault(wind, {.stated = {.datum = core::VerticalDatum::msl}}) ==
        Fault::no_datum_for_quantity);
  CHECK(fault(meta(core::GenericQuantity::value(), std::nullopt,
                   core::VerticalDatum::msl),
              {.stated = {.quantity = core::Quantity::wind_speed}}) ==
        Fault::no_datum_for_quantity);
  CHECK(fault(level_without_datum,
              {.stated = {.datum = core::VerticalDatum::stnd}}) ==
        Fault::datum_of_one_station);
}

TEST_CASE("nothing but a height is stated to be above a datum",
          "[core][settings]") {
  CHECK(fault(unnamed, {.stated = {.unit = core::SpeedUnit::knot,
                                   .datum = core::VerticalDatum::msl}}) ==
        Fault::datum_without_length);
  // One half is the file's.
  CHECK(fault(meta(core::GenericQuantity::value(), core::SpeedUnit::knot),
              {.stated = {.datum = core::VerticalDatum::msl}}) ==
        Fault::datum_without_length);
  CHECK(fault(meta(core::GenericQuantity::value(), std::nullopt,
                   core::VerticalDatum::msl),
              {.stated = {.unit = core::SpeedUnit::knot}}) ==
        Fault::datum_without_length);
}

TEST_CASE("a file's own odd unit is not the user's fault", "[core][settings]") {
  CHECK_FALSE(fault(meta(core::GenericQuantity::value(), core::SpeedUnit::knot,
                         core::VerticalDatum::msl),
                    {}));
  CHECK_FALSE(
      fault(meta(core::Quantity::wind_speed, core::LengthUnit::meter), {}));
}

TEST_CASE("a table has each quantity once", "[core][settings]") {
  const std::vector schema{level, unnamed};
  const auto made = core::SeriesSettings::make(
      schema,
      {.columns = {{}, {.stated = {.quantity = core::Quantity::water_level}}}});
  REQUIRE_FALSE(made.has_value());
  CHECK(made.error() == core::SettingsError{.fault = Fault::quantity_taken,
                                            .column = core::ColumnIndex{1}});
}

TEST_CASE("only heights are raised", "[core][settings]") {
  CHECK_FALSE(fault(level, moved(core::Raise{meters(0.12)})));
  CHECK_FALSE(fault(level_without_datum, moved(core::Raise{meters(0.12)})));
  CHECK(fault(wind, moved(core::Raise{meters(0.12)})) == Fault::not_a_height);
  CHECK(fault(unnamed, moved(core::Raise{meters(0.12)})) ==
        Fault::not_a_height);
  // Once its unit is stated, it is one.
  CHECK_FALSE(fault(unnamed, {.stated = {.unit = core::LengthUnit::meter},
                              .shift = core::Raise{meters(0.12)}}));
  CHECK(fault(level, moved(core::PlainOffset{0.12})) == Fault::is_a_height);
  CHECK_FALSE(fault(wind, moved(faster(0.12))));
  CHECK_FALSE(fault(unnamed, moved(core::PlainOffset{0.12})));
}

TEST_CASE("an offset is in the unit of its column", "[core][settings]") {
  CHECK(fault(wind, moved(core::PlainOffset{0.12})) ==
        Fault::offset_in_another_unit);
  // Stated anew, 5 kn are not 5 m/s.
  const core::PlainOffset knots{.by = 5.0, .unit = core::SpeedUnit::knot};
  CHECK_FALSE(fault(
      unnamed, {.stated = {.unit = core::SpeedUnit::knot}, .shift = knots}));
  CHECK(fault(unnamed, {.stated = {.unit = core::SpeedUnit::meter_per_second},
                        .shift = knots}) == Fault::offset_in_another_unit);
  CHECK(fault(unnamed, moved(knots)) == Fault::offset_in_another_unit);
}

TEST_CASE("another datum needs one to leave", "[core][settings]") {
  using enum core::VerticalDatum;
  const auto rebased = [](core::VerticalDatum from, core::VerticalDatum onto) {
    return core::Rebase{.from = from, .by = meters(0.12), .onto = onto};
  };
  CHECK_FALSE(fault(level, moved(rebased(navd88, mllw))));
  CHECK(fault(level_without_datum, moved(rebased(msl, mllw))) ==
        Fault::no_datum_to_leave);
  CHECK_FALSE(fault(level_without_datum,
                    {.stated = {.datum = msl}, .shift = rebased(msl, mllw)}));
  CHECK(
      fault(meta(core::Quantity::wind_speed, core::SpeedUnit::meter_per_second),
            moved(rebased(msl, mllw))) == Fault::not_a_height);
  CHECK(fault(level, moved(rebased(navd88, stnd))) ==
        Fault::datum_of_one_station);
}

TEST_CASE("an offset between two datums is of these two", "[core][settings]") {
  using enum core::VerticalDatum;
  const core::Rebase from_navd88{
      .from = navd88, .by = meters(0.12), .onto = mllw};
  // Stated to be on NAVD88, moved, then stated to be on MSL after all.
  CHECK(fault(level_without_datum,
              {.stated = {.datum = msl}, .shift = from_navd88}) ==
        Fault::leaves_another_datum);
  CHECK(fault(level_without_datum,
              {.stated = {.datum = mllw}, .shift = from_navd88}) ==
        Fault::leaves_another_datum);
  CHECK(fault(level, moved(core::Rebase{.from = navd88,
                                        .by = meters(0.12),
                                        .onto = navd88})) == Fault::same_datum);
  // Each station's own zero: one length cannot be right for all.
  CHECK(fault(meta(core::Quantity::water_level, core::LengthUnit::meter, stnd),
              moved(core::Rebase{
                  .from = stnd, .by = meters(0.12), .onto = navd88})) ==
        Fault::leaves_station_datum);
}

TEST_CASE("a shift by nothing is none", "[core][settings]") {
  const auto shift = [](const core::SeriesMeta& of, core::ColumnShift by) {
    const core::SeriesSettings settings = settings_of(of, moved(std::move(by)));
    return settings.column(core::ColumnIndex{0}).shift;
  };
  CHECK_FALSE(shift(level, core::Raise{meters(0.0)}).has_value());
  CHECK_FALSE(shift(wind, faster(0.0)).has_value());
  // This one says something: the two datums are one height.
  CHECK(shift(level, core::Rebase{.from = core::VerticalDatum::navd88,
                                  .by = meters(0.0),
                                  .onto = core::VerticalDatum::msl})
            .has_value());
}

TEST_CASE("a scale is a number that leaves something", "[core][settings]") {
  const auto by = [](double scale) {
    return core::ColumnSettings{.scale = scale};
  };
  CHECK_FALSE(fault(level, by(1.05)));
  CHECK_FALSE(fault(wind, by(-1.0)));
  CHECK_FALSE(fault(unnamed, by(2.0)));
  CHECK(fault(level, by(0.0)) == Fault::scale_is_zero);
  CHECK(fault(level, by(infinite)) == Fault::not_finite);
  CHECK(fault(level, by(std::numeric_limits<double>::quiet_NaN())) ==
        Fault::not_finite);
  const core::SeriesMeta direction =
      meta(core::Quantity::wind_direction, core::degree());
  CHECK(fault(direction, by(1.05)) == Fault::scale_of_direction);
  // Also of one that is a direction only by what the user says.
  CHECK(fault(unnamed, {.stated = {.quantity = core::Quantity::wind_direction},
                        .scale = 1.05}) == Fault::scale_of_direction);
  CHECK_FALSE(core::is_of_shift(Fault::scale_of_direction));
}

TEST_CASE("a scale of 1 is none", "[core][settings]") {
  const core::SeriesSettings settings = settings_of(level, {.scale = 1.0});
  CHECK(settings == settings_of(level, {}));
  const core::SeriesSettings scaled = settings_of(level, {.scale = 1.05});
  CHECK(scaled.column(core::ColumnIndex{0}).scale == 1.05);
}

TEST_CASE("each fault has its own name", "[core][settings]") {
  CHECK(core::to_token(Fault::column_count) == "column_count");
  CHECK(core::to_token(Fault::not_a_height) == "not_a_height");
  CHECK(core::to_token(Fault::leaves_another_datum) == "leaves_another_datum");
  CHECK(core::to_token(Fault::not_finite) == "not_finite");
  CHECK(core::to_token(Fault::scale_is_zero) == "scale_is_zero");
  CHECK(core::to_token(Fault::scale_of_direction) == "scale_of_direction");
  CHECK(core::to_token(Fault::time_out_of_range) == "time_out_of_range");
}

TEST_CASE("a direction stays within the circle", "[core][settings]") {
  const core::SeriesMeta direction =
      meta(core::Quantity::wind_direction, core::degree());
  const auto turned = [&](double value, double by) {
    const core::ColumnSettings settings =
        moved(core::PlainOffset{.by = by, .unit = core::degree()});
    const auto out =
        core::adjusted(
            core::TimeSeries::make({core::Time{0h}},
                                   {must(core::Sample::of(value))}, direction)
                .value(),
            settings_of(direction, settings), core::ColumnIndex{0})
            .value();
    const double turned_value = must(out.samples()[0].value());
    CHECK(turned_value == core::adjusted_value(value, direction, settings));
    return turned_value;
  };
  CHECK(turned(350.0, 20.0) == 10.0);
  CHECK(turned(10.0, -20.0) == 350.0);
  CHECK(turned(350.0, 10.0) == 0.0);
  CHECK(turned(10.0, -10.0 - 1e-14) < 360.0);
  CHECK(turned(90.0, 725.0) == 95.0);
  // Too much for a double is no direction, and least of all north.
  const auto beyond = core::adjusted(
      core::TimeSeries::make({core::Time{0h}}, {must(core::Sample::of(1e308))},
                             direction)
          .value(),
      settings_of(direction, moved(core::PlainOffset{.by = 1.7e308,
                                                     .unit = core::degree()})),
      core::ColumnIndex{0});
  REQUIRE(beyond.has_value());
  CHECK(beyond->samples()[0].is_missing());
  // As the file has it, when nothing turns it.
  CHECK(core::adjusted_value(360.0, direction, {}) == 360.0);
}

TEST_CASE("what a file leaves open can be stated", "[core][settings]") {
  using enum core::FileSays;
  using Fields = core::ColumnFields;
  CHECK(core::fields_of(level, {}) ==
        Fields{.quantity = known, .unit = known, .datum = known});
  CHECK(core::fields_of(wind, {}) ==
        Fields{.quantity = known, .unit = known, .datum = not_applicable});
  CHECK(core::fields_of(unnamed, {}) ==
        Fields{.quantity = open, .unit = open, .datum = open});
  // What is stated decides whether there is a datum.
  CHECK(core::fields_of(unnamed, {.quantity = core::Quantity::wind_speed})
            .datum == not_applicable);
  CHECK(core::fields_of(unnamed, {.unit = core::SpeedUnit::knot}).datum ==
        not_applicable);
  CHECK(core::fields_of(unnamed, {.unit = core::LengthUnit::foot}).datum ==
        open);
}

TEST_CASE("another quantity or unit drops what does not go with it",
          "[core][settings]") {
  const core::ColumnStatement height{.unit = core::LengthUnit::foot,
                                     .datum = core::VerticalDatum::msl};
  CHECK(core::without_misfits(unnamed, height) == height);
  core::ColumnStatement as_wind = height;
  as_wind.quantity = core::Quantity::wind_speed;
  CHECK(core::without_misfits(unnamed, as_wind) ==
        core::ColumnStatement{.quantity = core::Quantity::wind_speed});
  CHECK(core::without_misfits(unnamed, {.unit = core::SpeedUnit::knot,
                                        .datum = core::VerticalDatum::msl}) ==
        core::ColumnStatement{.unit = core::SpeedUnit::knot});
}

TEST_CASE("an offset is finite, in the column's unit too", "[core][settings]") {
  CHECK(fault(level, moved(core::Raise{meters(infinite)})) ==
        Fault::not_finite);
  CHECK(fault(level, moved(core::Rebase{.from = core::VerticalDatum::navd88,
                                        .by = meters(infinite),
                                        .onto = core::VerticalDatum::mllw})) ==
        Fault::not_finite);
  CHECK(fault(wind, moved(faster(infinite))) == Fault::not_finite);
  const core::SeriesMeta inches =
      meta(core::Quantity::water_level, core::LengthUnit::inch,
           core::VerticalDatum::msl);
  CHECK(fault(inches,
              moved(core::Raise{meters(std::numeric_limits<double>::max())})) ==
        Fault::not_finite);
}

TEST_CASE("a time shift is within the times of a file", "[core][settings]") {
  const std::vector schema{level};
  const auto shifted_by = [&](std::chrono::milliseconds later) {
    return core::SeriesSettings::make(schema,
                                      {.later = later, .columns = {{}}});
  };
  CHECK(
      shifted_by(std::chrono::milliseconds{core::max_abs_time_ms}).has_value());
  const auto beyond =
      shifted_by(std::chrono::milliseconds{-core::max_abs_time_ms - 1});
  REQUIRE_FALSE(beyond.has_value());
  CHECK(beyond.error() ==
        core::SettingsError{.fault = Fault::time_out_of_range});
}

TEST_CASE("adjusted series are what the core operations make",
          "[core][settings]") {
  const core::TimeSeries was = series(level);
  SECTION("as read") { CHECK(apply(level, {}) == was); }
  SECTION("raised: the datum stays") {
    CHECK(apply(level, moved(core::Raise{meters(0.5)})) ==
          core::scale_offset(
              was, must(core::Calibration::make({.scale = 1, .offset = 0.5}))));
  }
  SECTION("raised, in the series' own unit") {
    const core::SeriesMeta feet =
        meta(core::Quantity::water_level, core::LengthUnit::foot);
    const core::TimeSeries up = apply(feet, moved(core::Raise{meters(0.3048)}));
    CHECK_THAT(must(up.samples()[0].value()), WithinAbs(2.0, 1e-12));
  }
  SECTION("on another datum") {
    CHECK(
        apply(level, moved(core::Rebase{.from = core::VerticalDatum::navd88,
                                        .by = meters(0.5),
                                        .onto = core::VerticalDatum::mllw})) ==
        core::rebase(was, meters(0.5), core::VerticalDatum::mllw));
  }
  SECTION("scaled: the datum and the unit stay") {
    CHECK(apply(level, {.scale = 1.05}) ==
          core::scale_offset(was, must(core::Calibration::make(
                                      {.scale = 1.05, .offset = 0}))));
  }
  SECTION("later") {
    CHECK(apply(level, {}, 90min) == core::shift_time(was, 90min));
  }
}

TEST_CASE("the scale comes before the shift", "[core][settings]") {
  // As MetOceanViewer 4 had it: value * factor + shift.
  const core::ColumnSettings both{.scale = 2.0,
                                  .shift = core::Raise{meters(0.5)}};
  const core::TimeSeries out = apply(level, both);
  CHECK(out.samples()[0].value() == 2.5);
  CHECK_FALSE(out.samples()[1].value().has_value());
  CHECK(out.samples()[2].value() == -4.5);
  CHECK(core::adjusted_value(-2.5, level, both) == -4.5);
  CHECK(core::adjusted_value(-2.5, level, {.scale = 2.0}) == -5.0);
  CHECK(core::adjusted_meta(level, both) == level);
}

TEST_CASE("the statement, the shift and the time are applied in this order",
          "[core][settings]") {
  // The shift is in the stated unit.
  const core::ColumnSettings all{
      .stated = {.quantity = core::Quantity::water_level,
                 .unit = core::LengthUnit::foot,
                 .datum = core::VerticalDatum::navd88},
      .shift = core::Rebase{.from = core::VerticalDatum::navd88,
                            .by = core::Length::in(10, core::LengthUnit::foot),
                            .onto = core::VerticalDatum::mllw}};
  const core::TimeSeries out = apply(unnamed, all, 1h);
  CHECK_THAT(must(out.samples()[0].value()), WithinAbs(11.0, 1e-12));
  CHECK_FALSE(out.samples()[1].value().has_value());
  CHECK_THAT(must(out.samples()[2].value()), WithinAbs(7.5, 1e-12));
  CHECK(out.times()[0] == core::Time{1h});
  CHECK(out.meta().quantity() == core::QuantityId{core::Quantity::water_level});
  CHECK(out.meta().unit() == core::Unit{core::LengthUnit::foot});
  CHECK(out.meta().datum() == core::VerticalDatum::mllw);
  CHECK(out.meta().label() == "run");

  // What the dialog says beforehand is what comes out.
  CHECK(core::adjusted_meta(unnamed, all) == out.meta());
  CHECK_THAT(core::adjusted_value(1.0, unnamed, all), WithinAbs(11.0, 1e-12));
  CHECK(core::adjusted_value(1.0, unnamed, {}) == 1.0);
  CHECK(core::adjusted_meta(level, {}) == level);
}

TEST_CASE("a time beyond 64 bits is an error", "[core][settings]") {
  const core::TimeSeries last =
      core::TimeSeries::make({core::Time::max()}, {must(core::Sample::of(1.0))},
                             level)
          .value();
  CHECK(
      core::adjusted(last, settings_of(level, {}, 1ms), core::ColumnIndex{0}) ==
      std::unexpected{core::TimeOverflow{.index = 0}});
}

TEST_CASE("a unit fits the quantity it measures", "[core][settings]") {
  CHECK(core::unit_fits(core::Quantity::water_level, core::LengthUnit::foot));
  CHECK_FALSE(
      core::unit_fits(core::Quantity::water_level, core::SpeedUnit::knot));
  CHECK(core::unit_fits(core::Quantity::difference, core::SpeedUnit::knot));
  CHECK(core::unit_fits(core::GenericQuantity::value(), core::SpeedUnit::knot));
  CHECK(core::is_height(level));
  CHECK_FALSE(core::is_height(wind));
  CHECK_FALSE(core::is_height(meta(core::Quantity::water_level)));
}
