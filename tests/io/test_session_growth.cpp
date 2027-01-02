// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// How sessions grow (docs/session-format.md section 7): what a later version
// of ours reads in a file of today, and what this one makes of a later file.

#include <array>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstddef>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/enum_table.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/io/detail/station_catalog_text.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/session.hpp"
#include "mov/io/warning.hpp"
#include "mov/test/must.hpp"
#include "session_test_support.hpp"
#include "session_text.hpp"
#include "session_text_support.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace make = mov::test::session;
using io::ParseErrc;
using io::SessionFile;
using io::WarningCode;
using mov::test::must;
using mov::test::session::as_version;
using mov::test::session::damage_of;
using mov::test::session::has;
using mov::test::session::parse;
using mov::test::session::with;
using mov::test::session::with_first;
using mov::test::session::written;

[[nodiscard]] const core::SeriesMeta& first_column(const SessionFile& session) {
  return std::get<io::SessionStations>(session.work.layers.at(0).data)
      .table->schema()[0];
}

[[nodiscard]] const core::SeriesSettings& settings_of(
    const SessionFile& session) {
  return std::get<io::SessionStations>(session.work.layers.at(0).data).settings;
}
[[nodiscard]] core::ColumnShift shift_of(const SessionFile& session,
                                         core::ColumnIndex k) {
  return must(settings_of(session).column(k).shift);
}
// What is drawn of column `k` of the first layer's first station.
[[nodiscard]] std::vector<core::Sample> drawn_of(const SessionFile& session,
                                                 core::ColumnIndex k) {
  const auto& layer =
      std::get<io::SessionStations>(session.work.layers.at(0).data);
  const core::TimeSeries series =
      core::adjusted(layer.table->series(core::StationIndex{0}, k),
                     layer.settings, k)
          .value();
  return core::to_vector(series.samples());
}

// The tokens of a table, or of all enumerators up to `last`.
template <std::ranges::input_range R, class F>
[[nodiscard]] std::vector<std::string> words_of(const R& all, F token) {
  return core::to_vector(all | std::views::transform([&token](const auto& of) {
                           return std::string{std::invoke(token, of)};
                         }));
}
template <class E, class F>
[[nodiscard]] std::vector<std::string> words_up_to(E last, F token) {
  return words_of(
      std::views::iota(0U, static_cast<unsigned>(last) + 1U),
      [&token](unsigned i) { return std::invoke(token, static_cast<E>(i)); });
}
template <class E, std::size_t N>
[[nodiscard]] std::vector<std::string> words_of(
    const std::array<io::detail::catalog::TokenRow<E>, N>& rows) {
  return words_of(rows, [](const auto& row) { return row.token; });
}
template <class E>
[[nodiscard]] std::vector<std::string> units_up_to(E last) {
  return words_up_to(last, [](E of) {
    const core::Unit unit{of};
    return std::string{core::udunits(unit)};
  });
}

using Words = std::vector<std::string>;

}  // namespace

// ---- the words of a version ----------------------------------------------

// A word more is news to every reader there is: it takes a new minor version,
// or files that say 1.1 are damaged to those who read 1.1.
TEST_CASE("the words of version 1.1", "[io][session]") {
  namespace words = io::detail::session;
  namespace catalog = io::detail::catalog;
  INFO(
      "A word that is not listed here is new: raise the minor "
      "(io::session_minor), have minor_of (src/io/session_text.hpp) ask for "
      "it, then add it here and to docs/schemas/session-v1.schema.json. A "
      "quantity is new in two places only, and minor_of asks there: "
      "`stated.quantity`, and the `column` of an NDBC station. As the "
      "`quantity` of a column a token that is not known is the file's own.");
  CHECK(io::session_major == 1);
  CHECK(io::session_minor == 1);

  CHECK(words_up_to(core::Quantity::difference,
                    [](core::Quantity q) { return core::token(q); }) ==
        Words{"water_level",
              "water_level_prediction",
              "air_temperature",
              "water_temperature",
              "dew_point",
              "wind_speed",
              "wind_direction",
              "wind_gust",
              "wind_u",
              "wind_v",
              "air_pressure",
              "relative_humidity",
              "conductivity",
              "visibility",
              "current_u",
              "current_v",
              "wave_height",
              "wave_period_dominant",
              "wave_period_average",
              "wave_direction",
              "discharge",
              "salinity",
              "difference"});
  CHECK(words_of(core::Enumerators<core::VerticalDatum>::values,
                 [](core::VerticalDatum d) { return core::to_string(d); }) ==
        Words{"MHHW",   "MHW",    "MTL",    "MSL",     "MLW",    "MLLW",
              "NAVD88", "NGVD29", "IGLD85", "STND",    "HAT",    "LAT",
              "DTL",    "ODN",    "NHN",    "NN",      "NN2000", "CD",
              "AHD",    "TP",     "CGVD28", "CGVD2013"});
  CHECK(words_of(core::coops::every_datum, catalog::datum_token) ==
        Words{"MHHW", "MHW", "MTL", "MSL", "MLW", "MLLW", "NAVD88", "STND",
              "IGLD85"});
  CHECK(words_of(words::every_product,
                 [](const std::optional<core::coops::ProductChoice>& product) {
                   const words::ProductText text =
                       words::text_of(must(product));
                   return std::string{text.product} + " " +
                          std::string{text.interval.value_or("-")};
                 }) == Words{"water_level 6m",
                             "water_level 1m",
                             "water_level 1h",
                             "predictions 1m",
                             "predictions 5m",
                             "predictions 6m",
                             "predictions 10m",
                             "predictions 15m",
                             "predictions 30m",
                             "predictions 1h",
                             "observed_vs_predicted 6m",
                             "observed_vs_predicted 1h",
                             "air_temperature 6m",
                             "water_temperature 6m",
                             "wind 6m",
                             "air_pressure 6m",
                             "humidity 6m",
                             "conductivity 6m",
                             "salinity 6m",
                             "visibility 6m",
                             "air_temperature 1h",
                             "water_temperature 1h",
                             "wind 1h",
                             "air_pressure 1h",
                             "humidity 1h",
                             "conductivity 1h",
                             "salinity 1h",
                             "visibility 1h",
                             "air_gap -"});

  // The spellings of the units that are known: any other text is a unit too.
  CHECK(units_up_to(core::LengthUnit::nautical_mile) ==
        Words{"m", "ft", "in", "km", "mile", "nautical_mile"});
  CHECK(units_up_to(core::SpeedUnit::kilometer_per_hour) ==
        Words{"m s-1", "ft s-1", "knot", "mile hour-1", "km hour-1"});
  CHECK(units_up_to(core::PressureUnit::meter_of_water) ==
        Words{"Pa", "hPa", "millibar", "m H2O"});
  CHECK(units_up_to(core::DischargeUnit::cubic_foot_per_second) ==
        Words{"m3 s-1", "ft3 s-1"});
  CHECK(units_up_to(core::ConductivityUnit::microsiemens_per_centimeter) ==
        Words{"S m-1", "mS cm-1", "uS cm-1"});
  CHECK(units_up_to(core::TemperatureUnit::kelvin) ==
        Words{"degC", "degF", "K"});

  CHECK(words_of(words::station_kinds,
                 [](io::FileType kind) { return io::to_token(kind); }) ==
        Words{"station_netcdf", "foreign_cf_netcdf", "legacy_station_netcdf",
              "adcirc_netcdf", "dflow_netcdf", "imeds", "adcirc_ascii"});
  CHECK(words_up_to(core::DataSource::sa_water,
                    [](core::DataSource s) { return core::to_token(s); }) ==
        Words{"noaa_coops", "usgs", "ndbc", "harmonics", "adcirc", "dflowfm",
              "user", "kartverket", "pegelonline", "uk_ea", "eccc", "jma_tides",
              "ioos", "geonet", "qld_rivers", "qld_tides", "vic_rivers",
              "sa_water"});
  // Those a session can hold; a plain gauge's is a word that is not known.
  CHECK(core::AppNetworks::size == 3);
  CHECK(words_of(words::measure_tokens) ==
        Words{"observed", "predicted", "residual"});
  CHECK(words::model_token == "model");
  CHECK(words::model_minus_observed_token == "model_minus_observed");
  CHECK(words_of(words::unit_tokens) == Words{"metric", "english"});
  CHECK(words_of(words::role_tokens) == Words{"model", "observations"});
  CHECK(words_of(words::line_tokens) ==
        Words{"solid", "long_dashes", "dotted"});
  CHECK(words_of(words::datum_by_tokens) == Words{"default", "run", "user"});
  CHECK(words_of(words::mark_unit_tokens) == Words{"m", "ft"});
  CHECK(words_of(words::intercept_tokens) == Words{"free", "through_zero"});
  CHECK(words_of(words::answer_role_tokens) ==
        Words{"observed", "predicted", "other"});
}

// ---- the version that is written ------------------------------------------

TEST_CASE("a file says the lowest version that has all it uses",
          "[io][session]") {
  constexpr std::string_view first = R"("version":"1.0")";
  constexpr std::string_view second = R"("version":"1.1")";
  const std::string text = written(make::worked_example());
  CHECK(text.contains(first));
  CHECK(written(make::full()).contains(first));

  const auto [from, to] =
      GENERATE(std::pair{R"("onto":"NAVD88")", R"("onto":"NN2000")"},
               std::pair{R"("from":"MSL")", R"("from":"NHN")"});
  // Every place of the datum that the shift starts from says the same one.
  std::string newer = with(text, from, to);
  if (std::string_view{to}.contains("NHN")) {
    newer = with_first(newer, R"("datum":"MSL")", R"("datum":"NHN")");
  }
  const auto read = parse(newer);
  REQUIRE(read.has_value());
  CHECK(read->warnings.empty());
  CHECK(written(read->value).contains(second));
  CHECK(parse(written(read->value)).value().value == read->value);
}

// ---- a registry that has grown -------------------------------------------

// A quantity was a file's own when the file was written, and is one of the
// registry now.
TEST_CASE("a quantity that the registry has learned", "[io][session]") {
  const std::string text = written(make::worked_example());
  SECTION("is the registry's, whatever standard name it was given") {
    const auto read = parse(with_first(
        text, R"("quantity":"water_level")",
        R"("quantity":"water_level","standard_name":"height_of_mine")"));
    REQUIRE(read.has_value());
    CHECK(read->value == make::worked_example());
    CHECK(read->warnings.empty());
  }
  SECTION("loses a datum that it cannot have") {
    const auto read = parse(
        with(with_first(text, R"("quantity":"water_level","unit":"m")",
                        R"("quantity":"wind_speed","unit":"m s-1")"),
             R"(,"shift":{"rebase_m":0.11,"from":"MSL","onto":"NAVD88"})", ""));
    REQUIRE(read.has_value());
    CHECK(first_column(read->value).quantity() ==
          core::QuantityId{core::Quantity::wind_speed});
    CHECK_FALSE(first_column(read->value).datum().has_value());
    CHECK(
        has(read->warnings, WarningCode::session_datum_dropped, "wind_speed"));
  }
}

// Whether a series is a height is for the registry to say, and it says another
// thing in another version: the shift is the same number.
TEST_CASE("a shift is what this version calls it", "[io][session]") {
  using core::LengthUnit;
  constexpr std::string_view rebased =
      R"({"rebase_m":0.11,"from":"MSL","onto":"NAVD88"})";
  const std::string text = written(make::worked_example());
  const std::vector<core::Sample> drawn =
      drawn_of(make::worked_example(), core::ColumnIndex{0});

  SECTION("a height of an older file that is none now") {
    const std::string_view shift =
        GENERATE_COPY(rebased, R"({"raise_m":0.11})");
    const auto read = parse(with(with_first(text, R"("quantity":"water_level")",
                                            R"("quantity":"wave_height")"),
                                 rebased, shift));
    REQUIRE(read.has_value());
    CHECK(shift_of(read->value, core::ColumnIndex{0}) ==
          core::ColumnShift{
              core::PlainOffset{.by = 0.11, .unit = LengthUnit::meter}});
    CHECK(drawn_of(read->value, core::ColumnIndex{0}) == drawn);
    CHECK(
        has(read->warnings, WarningCode::session_datum_dropped, "wave_height"));
    CHECK(read->warnings.size() == 1);
  }
  SECTION("what a newer file adds to is a height here") {
    // A token that this registry does not have can have a datum.
    const auto read = parse(as_version(
        with(with_first(text, R"("quantity":"water_level","unit":"m")",
                        R"("quantity":"swell","unit":"m")"),
             rebased, R"({"add":0.11})"),
        "1.2"));
    REQUIRE(read.has_value());
    CHECK(shift_of(read->value, core::ColumnIndex{0}) ==
          core::ColumnShift{core::Raise{.by = make::meters(0.11)}});
    CHECK(drawn_of(read->value, core::ColumnIndex{0}) == drawn);
    CHECK(read->warnings.size() == 1);  // that the file is newer
  }
  SECTION("in the unit that is stated, without the datum that is") {
    const auto read = parse(with(written(make::full()),
                                 R"("quantity":"water_level_prediction")",
                                 R"("quantity":"wave_height")"));
    REQUIRE(read.has_value());
    const core::ColumnSettings column =
        settings_of(read->value).column(core::ColumnIndex{2});
    CHECK_FALSE(column.stated.datum.has_value());
    CHECK(column.shift == std::optional{core::ColumnShift{core::PlainOffset{
                              .by = make::meters(-0.5).as(LengthUnit::foot),
                              .unit = LengthUnit::foot}}});
    CHECK(
        has(read->warnings, WarningCode::session_datum_dropped, "wave_height"));
    CHECK(read->warnings.size() == 1);
  }
  SECTION("and what is no length stays what it was") {
    // Nobody calls 0.11 m of a speed a shift: the layer goes.
    const auto read =
        parse(with_first(text, R"("quantity":"water_level","unit":"m")",
                         R"("quantity":"wind_speed","unit":"m s-1")"));
    REQUIRE(read.has_value());
    CHECK(has(read->warnings, WarningCode::session_settings_unfit,
              "Ike, run 3: wind_speed: not_a_height"));
  }
}

// The places where a quantity of a later registry needs a later minor version,
// and the one where it does not.
TEST_CASE("a quantity that this registry does not have", "[io][session]") {
  const std::string text = written(make::full());
  SECTION("is the file's own as a column's quantity") {
    const auto read = parse(with_first(written(make::worked_example()),
                                       R"("quantity":"water_level")",
                                       R"("quantity":"surge")"));
    REQUIRE(read.has_value());
    CHECK(core::token(first_column(read->value).quantity()) == "surge");
    CHECK(read->warnings.empty());
  }
  SECTION("is no word of this version as what the user states") {
    CHECK(must(damage_of(parse(with_first(
                   text, R"("stated":{"quantity":"water_level_prediction")",
                   R"("stated":{"quantity":"surge")"))))
              .code == ParseErrc::bad_member);
  }
  SECTION("is no word of this version as the column of an NDBC station") {
    CHECK(must(damage_of(parse(with_first(text, R"("column":"wave_height")",
                                          R"("column":"surge")"))))
              .code == ParseErrc::bad_member);
  }
}

// ---- a union that has grown ----------------------------------------------

// A comparison all of whose stations are left out is none at all.
TEST_CASE("nothing compared is one thing", "[io][session]") {
  const std::string text = written(make::worked_example());
  const std::string member =
      R"([{"slot":0,"shown":true,"station":{"network":"noaa_coops",)"
      R"("id":"8761724","product":"water_level","interval":"6m",)"
      R"("datum":"NAVD88","datum_by":"run"}}])";
  CHECK(must(damage_of(parse(with(text, member, "[]")))).code ==
        ParseErrc::bad_member);
  const auto read = parse(as_version(
      with(text, member,
           R"([{"slot":0,"shown":true,"station":{"network":"bom","id":"1"}}])"),
      "1.2"));
  REQUIRE(read.has_value());
  CHECK(has(read->warnings, WarningCode::session_station_dropped, "1"));
  CHECK_FALSE(read->value.work.compare.has_value());
}

TEST_CASE("a network that is known and not built leaves out what names it",
          "[io][session]") {
  // In every version: the file is sound, and the program lacks the network.
  const std::string text = written(make::full());
  constexpr std::string_view of_buoy =
      R"("station":{"network":"ndbc","id":"42040")";
  const auto instead = GENERATE(as<std::string_view>{}, "kartverket", "uk_ea");
  const std::string other = with_first(
      text, of_buoy,
      std::format(R"("station":{{"network":"{}","id":"OSL")", instead));
  for (const std::string_view version : {"1.0", "1.1", "1.2"}) {
    CAPTURE(instead, version);
    const auto read = parse(as_version(other, version));
    REQUIRE(read.has_value());
    CHECK(has(read->warnings, WarningCode::session_station_dropped, "OSL"));
  }
  // One that nobody knows is damage in this version.
  const std::string nobody =
      with_first(text, of_buoy, R"("station":{"network":"bom","id":"1")");
  CHECK(must(damage_of(parse(as_version(nobody, "1.1")))).code ==
        ParseErrc::bad_member);
}

TEST_CASE("an alternative that is not known is a word that is not known",
          "[io][session]") {
  const std::string text = written(make::full());
  SECTION("a color or a shift leaves out the layer") {
    const std::string later =
        GENERATE_COPY(with(text, R"({"slot":2})", R"({"ramp":["a","b"]})"),
                      with(text, R"({"raise_m":-0.5})", R"({"tilt_m":[0,1]})"));
    CHECK(must(damage_of(parse(later))).code == ParseErrc::bad_member);
    const auto read = parse(as_version(later, "1.2"));
    REQUIRE(read.has_value());
    CHECK(
        has(read->warnings, WarningCode::session_layer_dropped, "Ike, run 3"));
  }
  SECTION("the range of Compare leaves out Compare") {
    const std::string later =
        with(text, R"("compare":{"range":{"latest_ms":3600000})",
             R"("compare":{"range":{"tides":2})");
    CHECK(must(damage_of(parse(later))).code == ParseErrc::bad_member);
    const auto read = parse(as_version(later, "1.2"));
    REQUIRE(read.has_value());
    CHECK(has(read->warnings, WarningCode::session_compare_dropped, ""));
    CHECK_FALSE(read->value.work.compare.has_value());
    CHECK_FALSE(read->value.view.compare.has_value());
  }
  SECTION("the range of the panel is none") {
    const std::string later =
        with(text, R"("range":{"from":1790809200000,"to":1790816400000})",
             R"("range":{"tides":2})");
    CHECK(must(damage_of(parse(later))).code == ParseErrc::bad_member);
    const auto read = parse(as_version(later, "1.2"));
    REQUIRE(read.has_value());
    CHECK_FALSE(read->value.view.range.has_value());
  }
  SECTION("the range of an answer leaves out the answer") {
    const std::string later =
        with(text, R"({"latest_ms":3888000000})", R"({"tides":2})");
    CHECK(must(damage_of(parse(later))).code == ParseErrc::bad_member);
    const auto read = parse(as_version(later, "1.2"));
    REQUIRE(read.has_value());
    CHECK(read->value.answers.size() == make::full().answers.size() - 1);
  }
  SECTION("a station is not compared") {
    const std::string later = with(text, R"("station":{"layer":1,"station":1})",
                                   R"("station":{"mooring":"M7"})");
    CHECK(must(damage_of(parse(later))).code == ParseErrc::bad_member);
    const auto read = parse(as_version(later, "1.2"));
    REQUIRE(read.has_value());
    CHECK_FALSE(must(read->value.work.compare).members.at(4).has_value());
  }
  SECTION("nothing at all is damage in every version") {
    const std::string none = GENERATE_COPY(
        with(text, R"({"slot":2})", "{}"),
        with(text, R"({"raise_m":-0.5})", "{}"),
        with(text, R"({"latest_ms":3888000000})", "{}"),
        with(text, R"("station":{"layer":1,"station":1})", R"("station":{})"));
    CHECK(must(damage_of(parse(as_version(none, "1.2")))).code ==
          ParseErrc::bad_member);
  }
}
