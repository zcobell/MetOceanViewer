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
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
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
// or files that say 1.0 are damaged to those who read 1.0.
TEST_CASE("the words of version 1.0", "[io][session]") {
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
  CHECK(io::session_minor == 0);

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
        Words{"MHHW", "MHW", "MTL", "MSL", "MLW", "MLLW", "NAVD88", "NGVD29",
              "IGLD85", "STND", "HAT", "LAT", "DTL"});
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
  CHECK(words_up_to(core::DataSource::user,
                    [](core::DataSource s) { return core::to_token(s); }) ==
        Words{"noaa_coops", "usgs", "ndbc", "harmonics", "adcirc", "dflowfm",
              "user"});
  CHECK(words_of(catalog::every_kind, [](catalog::CatalogKind kind) {
          return core::to_token(catalog::source_of(kind));
        }) == Words{"noaa_coops", "usgs", "ndbc"});
  CHECK(words_of(words::measure_tokens) ==
        Words{"observed", "predicted", "residual"});
  CHECK(words::model_token == "model");
  CHECK(words::model_minus_observed_token == "model_minus_observed");
  CHECK(words_of(words::unit_tokens) == Words{"metric", "english"});
  CHECK(words_of(words::role_tokens) == Words{"model", "observations"});
  CHECK(words_of(words::datum_by_tokens) == Words{"default", "run", "user"});
  CHECK(words_of(words::mark_unit_tokens) == Words{"m", "ft"});
  CHECK(words_of(words::intercept_tokens) == Words{"free", "through_zero"});
  CHECK(words_of(words::answer_role_tokens) ==
        Words{"observed", "predicted", "other"});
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
    const std::string wind =
        with_first(text, R"("quantity":"water_level","unit":"m")",
                   R"("quantity":"wind_speed","unit":"m s-1")");
    constexpr std::string_view rebased =
        R"(,"shift":{"rebase_m":0.11,"from":"MSL","onto":"NAVD88"})";
    // What was put on another datum is no height now: the layer goes.
    const auto shifted = parse(wind);
    REQUIRE(shifted.has_value());
    CHECK(has(shifted->warnings, WarningCode::session_layer_dropped,
              "Ike, run 3"));
    const auto read = parse(with(wind, rebased, ""));
    REQUIRE(read.has_value());
    CHECK(first_column(read->value).quantity() ==
          core::QuantityId{core::Quantity::wind_speed});
    CHECK_FALSE(first_column(read->value).datum().has_value());
    CHECK(
        has(read->warnings, WarningCode::session_datum_dropped, "wind_speed"));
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
  SECTION("is no word of 1.0 as what the user states") {
    CHECK(must(damage_of(parse(with_first(
                   text, R"("stated":{"quantity":"water_level_prediction")",
                   R"("stated":{"quantity":"surge")"))))
              .code == ParseErrc::bad_member);
  }
  SECTION("is no word of 1.0 as the column of an NDBC station") {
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
      "1.1"));
  REQUIRE(read.has_value());
  CHECK(has(read->warnings, WarningCode::session_station_dropped, "1"));
  CHECK_FALSE(read->value.work.compare.has_value());
}

TEST_CASE("an alternative that is not known is a word that is not known",
          "[io][session]") {
  const std::string text = written(make::full());
  SECTION("a color or a shift leaves out the layer") {
    const std::string later =
        GENERATE_COPY(with(text, R"({"slot":2})", R"({"ramp":["a","b"]})"),
                      with(text, R"({"raise_m":-0.5})", R"({"tilt_m":[0,1]})"));
    CHECK(must(damage_of(parse(later))).code == ParseErrc::bad_member);
    const auto read = parse(as_version(later, "1.1"));
    REQUIRE(read.has_value());
    CHECK(
        has(read->warnings, WarningCode::session_layer_dropped, "Ike, run 3"));
  }
  SECTION("the range of Compare leaves out Compare") {
    const std::string later =
        with(text, R"("compare":{"range":{"latest_ms":3600000})",
             R"("compare":{"range":{"tides":2})");
    CHECK(must(damage_of(parse(later))).code == ParseErrc::bad_member);
    const auto read = parse(as_version(later, "1.1"));
    REQUIRE(read.has_value());
    CHECK(has(read->warnings, WarningCode::session_compare_dropped, ""));
    CHECK_FALSE(read->value.work.compare.has_value());
    CHECK_FALSE(read->value.view.highlighted.has_value());
  }
  SECTION("the range of the panel is none") {
    const std::string later =
        with(text, R"("range":{"from":1790809200000,"to":1790816400000})",
             R"("range":{"tides":2})");
    CHECK(must(damage_of(parse(later))).code == ParseErrc::bad_member);
    const auto read = parse(as_version(later, "1.1"));
    REQUIRE(read.has_value());
    CHECK_FALSE(read->value.view.range.has_value());
  }
  SECTION("the range of an answer leaves out the answer") {
    const std::string later =
        with(text, R"({"latest_ms":3888000000})", R"({"tides":2})");
    CHECK(must(damage_of(parse(later))).code == ParseErrc::bad_member);
    const auto read = parse(as_version(later, "1.1"));
    REQUIRE(read.has_value());
    CHECK(read->value.answers.size() == make::full().answers.size() - 1);
  }
  SECTION("a station is not compared") {
    const std::string later = with(text, R"("station":{"layer":1,"station":1})",
                                   R"("station":{"mooring":"M7"})");
    CHECK(must(damage_of(parse(later))).code == ParseErrc::bad_member);
    const auto read = parse(as_version(later, "1.1"));
    REQUIRE(read.has_value());
    CHECK_FALSE(must(read->value.work.compare).members.at(4).has_value());
  }
  SECTION("nothing at all is damage in every version") {
    const std::string none = GENERATE_COPY(
        with(text, R"({"slot":2})", "{}"),
        with(text, R"({"raise_m":-0.5})", "{}"),
        with(text, R"({"latest_ms":3888000000})", "{}"),
        with(text, R"("station":{"layer":1,"station":1})", R"("station":{})"));
    CHECK(must(damage_of(parse(as_version(none, "1.1")))).code ==
          ParseErrc::bad_member);
  }
}
