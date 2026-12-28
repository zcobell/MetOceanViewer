// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// view::SeriesSettings and adjusted (mov/view/series_settings.hpp): what the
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
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
#include "mov/view/series_settings.hpp"

namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;
using Catch::Matchers::WithinAbs;
using mov::test::must;
using Fault = view::SettingsFault;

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
view::ColumnSettings moved(view::ColumnShift by) { return {.shift = by}; }

/// What make says of one column with `settings`.
std::optional<Fault> fault(const core::SeriesMeta& of,
                           view::ColumnSettings settings) {
  const std::vector schema{of};
  const auto made =
      view::SeriesSettings::make(schema, {.columns = {std::move(settings)}});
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

view::SeriesSettings settings_of(const core::SeriesMeta& of,
                                 view::ColumnSettings column,
                                 std::chrono::milliseconds later = 0ms) {
  const std::vector schema{of};
  return view::SeriesSettings::make(
             schema, {.later = later, .columns = {std::move(column)}})
      .value();
}

core::TimeSeries apply(const core::SeriesMeta& of, view::ColumnSettings column,
                       std::chrono::milliseconds later = 0ms) {
  return view::adjusted(series(of), settings_of(of, std::move(column), later),
                        core::ColumnIndex{0})
      .value();
}

}  // namespace

TEST_CASE("settings that change nothing fit any file", "[view][settings]") {
  const std::vector schema{level, wind, unnamed};
  const auto plain = view::SeriesSettings::as_read(schema);
  CHECK(plain.columns().size() == 3);
  CHECK(plain.later() == 0ms);
  CHECK(view::SeriesSettings::make(schema, plain.fields()) == plain);
  // Equal settings are equal however they were made: a display's identity.
  CHECK(plain == view::SeriesSettings::as_read(schema));
}

TEST_CASE("there is a ColumnSettings for each column", "[view][settings]") {
  const std::vector schema{level, wind};
  const auto made = view::SeriesSettings::make(schema, {.columns = {{}}});
  REQUIRE_FALSE(made.has_value());
  CHECK(made.error() == view::SettingsError{.fault = Fault::column_count});
}

TEST_CASE("a statement must not contradict the file", "[view][settings]") {
  CHECK(fault(level, {.stated = {.quantity = core::Quantity::wind_speed}}) ==
        Fault::quantity_known);
  CHECK(fault(level, {.stated = {.unit = core::LengthUnit::foot}}) ==
        Fault::unit_known);
  CHECK(fault(level, {.stated = {.datum = core::VerticalDatum::msl}}) ==
        Fault::datum_known);
  // Not even by saying the same: there is nothing to state.
  CHECK(fault(level, {.stated = {.datum = core::VerticalDatum::navd88}}) ==
        Fault::datum_known);
}

TEST_CASE("a statement adds what the file leaves out", "[view][settings]") {
  CHECK_FALSE(
      fault(unnamed, {.stated = {.quantity = core::Quantity::water_level,
                                 .unit = core::LengthUnit::foot,
                                 .datum = core::VerticalDatum::mllw}}));
  CHECK_FALSE(fault(unnamed, {.stated = {.datum = core::VerticalDatum::msl}}));
  CHECK_FALSE(fault(unnamed, {.stated = {.unit = core::SpeedUnit::knot}}));
}

TEST_CASE("the parts of a statement must go together", "[view][settings]") {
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

TEST_CASE("a file's own odd unit is not the user's fault", "[view][settings]") {
  CHECK_FALSE(
      fault(meta(core::Quantity::wind_speed, core::LengthUnit::meter), {}));
}

TEST_CASE("a table has each quantity once", "[view][settings]") {
  const std::vector schema{level, unnamed};
  const auto made = view::SeriesSettings::make(
      schema,
      {.columns = {{}, {.stated = {.quantity = core::Quantity::water_level}}}});
  REQUIRE_FALSE(made.has_value());
  CHECK(made.error() == view::SettingsError{.fault = Fault::quantity_taken,
                                            .column = core::ColumnIndex{1}});
}

TEST_CASE("only heights are raised", "[view][settings]") {
  CHECK_FALSE(fault(level, moved(view::Raise{meters(0.12)})));
  CHECK_FALSE(fault(level_without_datum, moved(view::Raise{meters(0.12)})));
  CHECK(fault(wind, moved(view::Raise{meters(0.12)})) == Fault::not_a_height);
  CHECK(fault(unnamed, moved(view::Raise{meters(0.12)})) ==
        Fault::not_a_height);
  // Once its unit is stated, it is one.
  CHECK_FALSE(fault(unnamed, {.stated = {.unit = core::LengthUnit::meter},
                              .shift = view::Raise{meters(0.12)}}));
  CHECK(fault(level, moved(view::PlainOffset{0.12})) == Fault::is_a_height);
  CHECK_FALSE(fault(wind, moved(view::PlainOffset{0.12})));
  CHECK_FALSE(fault(unnamed, moved(view::PlainOffset{0.12})));
}

TEST_CASE("another datum needs one to leave", "[view][settings]") {
  const view::ColumnShift onto_mllw =
      view::Rebase{.by = meters(0.12), .onto = core::VerticalDatum::mllw};
  CHECK_FALSE(fault(level, moved(onto_mllw)));
  CHECK(fault(level_without_datum, moved(onto_mllw)) ==
        Fault::no_datum_to_leave);
  CHECK_FALSE(fault(
      level_without_datum,
      {.stated = {.datum = core::VerticalDatum::msl}, .shift = onto_mllw}));
  CHECK(fault(wind, moved(onto_mllw)) == Fault::not_a_height);
  CHECK(fault(level, moved(view::Rebase{.by = meters(0),
                                        .onto = core::VerticalDatum::stnd})) ==
        Fault::datum_of_one_station);
}

TEST_CASE("an offset is finite, in the column's unit too", "[view][settings]") {
  CHECK(fault(level, moved(view::Raise{meters(infinite)})) ==
        Fault::not_finite);
  CHECK(fault(level, moved(view::Rebase{.by = meters(infinite),
                                        .onto = core::VerticalDatum::mllw})) ==
        Fault::not_finite);
  CHECK(fault(wind, moved(view::PlainOffset{infinite})) == Fault::not_finite);
  const core::SeriesMeta inches =
      meta(core::Quantity::water_level, core::LengthUnit::inch,
           core::VerticalDatum::msl);
  CHECK(fault(inches,
              moved(view::Raise{meters(std::numeric_limits<double>::max())})) ==
        Fault::not_finite);
}

TEST_CASE("a time shift is within the times of a file", "[view][settings]") {
  const std::vector schema{level};
  const auto shifted_by = [&](std::chrono::milliseconds later) {
    return view::SeriesSettings::make(schema,
                                      {.later = later, .columns = {{}}});
  };
  CHECK(
      shifted_by(std::chrono::milliseconds{core::max_abs_time_ms}).has_value());
  const auto beyond =
      shifted_by(std::chrono::milliseconds{-core::max_abs_time_ms - 1});
  REQUIRE_FALSE(beyond.has_value());
  CHECK(beyond.error() ==
        view::SettingsError{.fault = Fault::time_out_of_range});
}

TEST_CASE("adjusted series are what the core operations make",
          "[view][settings]") {
  const core::TimeSeries was = series(level);
  SECTION("as read") { CHECK(apply(level, {}) == was); }
  SECTION("raised: the datum stays") {
    CHECK(apply(level, moved(view::Raise{meters(0.5)})) ==
          core::scale_offset(
              was, must(core::Calibration::make({.scale = 1, .offset = 0.5}))));
  }
  SECTION("raised, in the series' own unit") {
    const core::SeriesMeta feet =
        meta(core::Quantity::water_level, core::LengthUnit::foot);
    const core::TimeSeries up = apply(feet, moved(view::Raise{meters(0.3048)}));
    CHECK_THAT(must(up.samples()[0].value()), WithinAbs(2.0, 1e-12));
  }
  SECTION("on another datum") {
    CHECK(
        apply(level, moved(view::Rebase{.by = meters(0.5),
                                        .onto = core::VerticalDatum::mllw})) ==
        core::rebase(was, meters(0.5), core::VerticalDatum::mllw));
  }
  SECTION("later") {
    CHECK(apply(level, {}, 90min) == core::shift_time(was, 90min));
  }
}

TEST_CASE(
    "the statement, the scale, the shift and the time are applied in "
    "this order",
    "[view][settings]") {
  // The shift is in the stated unit, and is not scaled.
  const view::ColumnSettings all{
      .stated = {.quantity = core::Quantity::water_level,
                 .unit = core::LengthUnit::foot,
                 .datum = core::VerticalDatum::navd88},
      .scale = must(core::Calibration::make({.scale = 2.0, .offset = 1.0})),
      .shift = view::Rebase{.by = core::Length::in(10, core::LengthUnit::foot),
                            .onto = core::VerticalDatum::mllw}};
  const core::TimeSeries out = apply(unnamed, all, 1h);
  CHECK_THAT(must(out.samples()[0].value()), WithinAbs(13.0, 1e-12));
  CHECK_FALSE(out.samples()[1].value().has_value());
  CHECK_THAT(must(out.samples()[2].value()), WithinAbs(6.0, 1e-12));
  CHECK(out.times()[0] == core::Time{1h});
  CHECK(out.meta().quantity() == core::QuantityId{core::Quantity::water_level});
  CHECK(out.meta().unit() == core::Unit{core::LengthUnit::foot});
  CHECK(out.meta().datum() == core::VerticalDatum::mllw);
  CHECK(out.meta().label() == "run");

  // What the dialog says beforehand is what comes out.
  CHECK(view::adjusted_meta(unnamed, all) == out.meta());
  CHECK_THAT(view::adjusted_value(1.0, unnamed, all), WithinAbs(13.0, 1e-12));
  CHECK(view::adjusted_value(1.0, unnamed, {}) == 1.0);
  CHECK(view::adjusted_meta(level, {}) == level);
}

TEST_CASE("a time beyond 64 bits is an error", "[view][settings]") {
  const core::TimeSeries last =
      core::TimeSeries::make({core::Time::max()}, {must(core::Sample::of(1.0))},
                             level)
          .value();
  CHECK(
      view::adjusted(last, settings_of(level, {}, 1ms), core::ColumnIndex{0}) ==
      std::unexpected{core::TimeOverflow{.index = 0}});
}

TEST_CASE("a unit fits the quantity it measures", "[view][settings]") {
  CHECK(view::unit_fits(core::Quantity::water_level, core::LengthUnit::foot));
  CHECK_FALSE(
      view::unit_fits(core::Quantity::water_level, core::SpeedUnit::knot));
  CHECK(view::unit_fits(core::Quantity::difference, core::SpeedUnit::knot));
  CHECK(view::unit_fits(core::GenericQuantity::value(), core::SpeedUnit::knot));
  CHECK(view::is_height(level));
  CHECK_FALSE(view::is_height(wind));
  CHECK_FALSE(view::is_height(meta(core::Quantity::water_level)));
}
