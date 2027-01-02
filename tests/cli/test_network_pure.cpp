// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The pure parts of `fetch` and `stations`: the CO-OPS rule table, the
// selections against a catalog, the memory bound, the table a fetch
// writes, the station lists and the key file (docs/providers-design.md
// section 9).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "cli_harness.hpp"
#include "mov/cli/coops_products.hpp"
#include "mov/cli/describe.hpp"
#include "mov/cli/fetch_plan.hpp"
#include "mov/cli/fetched.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/cli/selection.hpp"
#include "mov/cli/series_output.hpp"
#include "mov/cli/station_list.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/estimate.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/series_table.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/fixture.hpp"

#if !defined(_WIN32)
#include <sys/stat.h>
#endif

namespace {

namespace cli = mov::cli;
namespace cc = mov::core::coops;
namespace cu = mov::core::usgs;
namespace core = mov::core;
namespace io = mov::io;
using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

/// Every type of P: an area without --type.
template <class P>
constexpr core::TypeSet all = core::every_type_of<P>();

core::Time utc(std::string_view text) {
  return core::parse_utc_datetime(text).value();
}

core::TimeRange range(std::string_view a, std::string_view b) {
  return core::TimeRange::make(utc(a), utc(b)).value();
}

template <class P>
core::StationId<P> id(std::string_view text) {
  return core::StationId<P>::make(text).value();
}

template <class P>
io::Catalog<P> catalog(std::string_view fixture) {
  auto read = io::read_station_catalog(mov::test::fixture(fixture),
                                       utc("2026-10-16T00:00:00Z"), {})
                  .and_then([](io::Read<io::StationCatalog> r) {
                    return io::catalog_of<P>(std::move(r));
                  });
  REQUIRE(read.has_value());
  return std::move(read->value);
}

cli::CoopsChoice choice(std::string_view product,
                        std::optional<std::string_view> interval,
                        std::optional<cc::Datum> datum) {
  auto c = cli::coops_product(product, interval, datum);
  REQUIRE(c.has_value());
  return *c;
}

cc::Product product_of(std::string_view product,
                       std::optional<std::string_view> interval,
                       std::optional<cc::Datum> datum) {
  const cli::CoopsChoice c = choice(product, interval, datum);
  return c.product();
}

/// A sample that is a value (a test input is always finite).
core::Sample sample(double v) {
  const std::optional<core::Sample> s = core::Sample::of(v);
  REQUIRE(s.has_value());
  return s.value_or(core::Sample{});
}

cli::BoundingBox box_of(double west, double south, double east, double north) {
  const auto box = cli::BoundingBox::make(west, south, east, north);
  REQUIRE(box.has_value());
  return *box;  // NOLINT(bugprone-unchecked-optional-access): REQUIRE'd
}

core::TimeSeries series(core::Quantity q, std::string_view unit,
                        const std::vector<std::string_view>& times,
                        const std::vector<double>& values) {
  core::TimeAxis axis;
  for (auto t : times) {
    axis.push_back(utc(t));
  }
  std::vector<core::Sample> samples;
  samples.reserve(values.size());
  for (const double v : values) {
    samples.push_back(sample(v));
  }
  return core::TimeSeries::make(
             std::move(axis), std::move(samples),
             core::SeriesMeta::make(
                 {.quantity = q, .label = {}, .unit = core::parse_unit(unit)}))
      .value();
}

core::FileStation file_station(std::string_view id_text) {
  return core::FileStation{
      .id = core::StationKey::make(std::string{id_text}).value(),
      .name = core::StationText::make(std::string{id_text}).value(),
      .location = core::Location::make({.lat = 30.0, .lon = -88.0}).value(),
      .native = std::nullopt,
      .source = std::nullopt};
}

}  // namespace

// ---- the CO-OPS rule table --------------------------------------------------

TEST_CASE("coops_product: every row and its default interval",
          "[cli][coops_products]") {
  CHECK(product_of("water_level", std::nullopt, cc::Datum::mllw) ==
        cc::Product{cc::WaterLevel{
            .kind = cc::ObservedLevel{.series = cc::Observed::six_minute},
            .datum = core::Required<cc::Datum>{cc::Datum::mllw}}});
  CHECK(product_of("water_level", "1m", cc::Datum::msl) ==
        cc::Product{cc::WaterLevel{
            .kind = cc::ObservedLevel{.series = cc::Observed::one_minute},
            .datum = core::Required<cc::Datum>{cc::Datum::msl}}});
  CHECK(product_of("predictions", "15m", cc::Datum::msl) ==
        cc::Product{cc::WaterLevel{
            .kind =
                cc::PredictedLevel{.interval = cc::PredictionInterval::fifteen},
            .datum = core::Required<cc::Datum>{cc::Datum::msl}}});
  CHECK(std::holds_alternative<cc::AirGap>(
      product_of("air_gap", std::nullopt, std::nullopt)));
  CHECK(choice("wind_direction", std::nullopt, std::nullopt).wind_component() ==
        cli::WindComponent::direction);
  CHECK(choice("humidity", "1h", std::nullopt).wind_component() ==
        std::nullopt);
  for (const std::string_view name : cli::coops_product_names()) {
    CAPTURE(name);
    const bool water = name == "water_level" or name == "predictions" or
                       name == "observed_vs_predicted";
    const auto c = cli::coops_product(
        name, std::nullopt,
        water ? std::optional<cc::Datum>{cc::Datum::msl} : std::nullopt);
    CHECK(c.has_value());
  }
}

TEST_CASE("coops_product: the refusals", "[cli][coops_products]") {
  using E = cli::CoopsProductErrc;
  CHECK(cli::coops_product("tide", std::nullopt, std::nullopt).error() ==
        E::unknown_product);
  CHECK(cli::coops_product("air_pressure", "1m", std::nullopt).error() ==
        E::interval_not_allowed);
  CHECK(cli::coops_product("air_gap", "6m", std::nullopt).error() ==
        E::interval_refused);
  CHECK(cli::coops_product("water_level", std::nullopt, std::nullopt).error() ==
        E::datum_required);
  CHECK(cli::coops_product("salinity", std::nullopt, cc::Datum::msl).error() ==
        E::datum_refused);
  CHECK(cli::allowed_intervals("predictions") ==
        "6m, 1h, 1m, 5m, 10m, 15m, 30m");
}

TEST_CASE("parse_coops_datum: names, any case", "[cli][coops_products]") {
  CHECK(cli::parse_coops_datum("msl") == cc::Datum::msl);
  CHECK(cli::parse_coops_datum("NAVD88") == cc::Datum::navd88);
  CHECK(cli::parse_coops_datum("NAVD") == cc::Datum::navd88);
  CHECK(cli::parse_coops_datum("igld") == cc::Datum::igld85);
  CHECK(cli::parse_coops_datum("LWI") == std::nullopt);
}

// ---- selections -------------------------------------------------------------

TEST_CASE("parse_stations_file: ids, comments and blank lines",
          "[cli][selection]") {
  const auto list =
      cli::parse_stations_file<Coops>("# gulf\n8729840\n\n  8771972  \r\n");
  REQUIRE(list.has_value());
  CHECK(list->ids == std::vector{id<Coops>("8729840"), id<Coops>("8771972")});
  using E = cli::StationsFileErrc;
  CHECK(cli::parse_stations_file<Coops>("8729840\nnot an id\n").error() ==
        cli::StationsFileError{.code = E::bad_id, .line = 2});
  CHECK(cli::parse_stations_file<Coops>("8729840\n8729840\n").error() ==
        cli::StationsFileError{.code = E::repeated_id, .line = 2});
  CHECK(cli::parse_stations_file<Coops>("# none\n").error().code == E::empty);
}

TEST_CASE("select_stations: named stations must be listed and offer it",
          "[cli][selection]") {
  const auto coops = catalog<Coops>("io/station_catalog/coops_lists.json");
  const auto offers =
      cli::offer_check(choice("water_level", std::nullopt, cc::Datum::msl));
  const auto ok = cli::select_stations<Coops>(
      coops, cli::StationList<Coops>{.ids = {id<Coops>("8729840")}}, offers,
      all<Coops>, "the catalog", cli::HelpTopic::fetch);
  REQUIRE(ok.has_value());
  REQUIRE(ok->entries.size() == 1);

  const auto missing = cli::select_stations<Coops>(
      coops, cli::StationList<Coops>{.ids = {id<Coops>("1234567")}}, offers,
      all<Coops>, "the catalog", cli::HelpTopic::fetch);
  REQUIRE(not missing.has_value());
  CHECK(missing.error().code == cli::UsageErrc::not_in_catalog);
  CHECK(cli::describe(missing.error())
            .message.find("1234567' is not in the catalog") !=
        std::string::npos);

  // Buffalo serves IGLD only: MSL is not offered, and the message says so.
  const auto buffalo = cli::select_stations<Coops>(
      coops, cli::StationList<Coops>{.ids = {id<Coops>("9063020")}}, offers,
      all<Coops>, "the catalog", cli::HelpTopic::fetch);
  REQUIRE(not buffalo.has_value());
  CHECK(buffalo.error().code == cli::UsageErrc::not_offered);
  CHECK(buffalo.error().expected.find("(it serves stnd, igld85)") !=
        std::string::npos);
}

TEST_CASE("select_stations: an area keeps the stations that offer it",
          "[cli][selection]") {
  const auto coops = catalog<Coops>("io/station_catalog/coops_lists.json");
  // Pensacola and San Luis Pass have wind; the Texas visibility station not.
  const auto box = box_of(-98.0, 25.0, -85.0, 31.0);
  const auto selected = cli::select_stations<Coops>(
      coops, box,
      cli::offer_check(choice("wind_speed", std::nullopt, std::nullopt)),
      all<Coops>, "the catalog", cli::HelpTopic::fetch);
  REQUIRE(selected.has_value());
  REQUIRE(selected->entries.size() == 2);
  CHECK(selected->entries[0].station.id == id<Coops>("8729840"));
  CHECK(selected->entries[1].station.id == id<Coops>("8771972"));
  // The Texas visibility station and East Sabine Lake (predictions only),
  // each under its type (decision 90).
  CHECK(selected->not_offered.total() == 2);
  CHECK(cli::by_type_text(selected->not_offered) == "met 1, predictions 1");

  // --type predictions: East Sabine Lake alone is a candidate.
  const auto predicted_only = cli::select_stations<Coops>(
      coops, box,
      cli::offer_check(choice("wind_speed", std::nullopt, std::nullopt)),
      core::TypeSet{core::StationType::coops_predictions}, "the catalog",
      cli::HelpTopic::fetch);
  REQUIRE(predicted_only.has_value());
  CHECK(predicted_only->entries.empty());
  CHECK(cli::by_type_text(predicted_only->not_offered) == "predictions 1");
  // --type water_level: no station left out; Pensacola and San Luis Pass.
  const auto gauges = cli::select_stations<Coops>(
      coops, box,
      cli::offer_check(choice("wind_speed", std::nullopt, std::nullopt)),
      core::TypeSet{core::StationType::coops_water_level}, "the catalog",
      cli::HelpTopic::fetch);
  REQUIRE(gauges.has_value());
  CHECK(gauges->entries.size() == 2);
  CHECK(gauges->not_offered.total() == 0);
  CHECK(cli::by_type_text(gauges->not_offered).empty());
  // A station of several types counts under the first one the area
  // takes: Pensacola (water_level, met) for a salinity request.
  const auto salinity =
      cli::offer_check(choice("salinity", std::nullopt, std::nullopt));
  const auto pensacola_box = box_of(-87.3, 30.3, -87.1, 30.5);
  CHECK(cli::by_type_text(cli::select_stations<Coops>(
                              coops, pensacola_box, salinity, all<Coops>,
                              "the catalog", cli::HelpTopic::fetch)
                              ->not_offered) == "water_level 1");
  CHECK(cli::by_type_text(cli::select_stations<Coops>(
                              coops, pensacola_box, salinity,
                              core::TypeSet{core::StationType::coops_met},
                              "the catalog", cli::HelpTopic::fetch)
                              ->not_offered) == "met 1");
  // Named stations are taken whatever their types.
  CHECK(cli::select_stations<Coops>(
            coops, cli::StationList<Coops>{.ids = {id<Coops>("8729840")}},
            cli::offers_anything<Coops>(),
            core::TypeSet{core::StationType::coops_predictions}, "the catalog",
            cli::HelpTopic::fetch)
            ->entries.size() == 1);

  const auto near = cli::select_stations<Coops>(
      coops,
      cli::Near{
          .point = core::Location::make({.lat = 29.0, .lon = -95.0}).value(),
          .radius = std::nullopt},
      cli::offer_check(choice("wind_speed", std::nullopt, std::nullopt)),
      all<Coops>, "the catalog", cli::HelpTopic::fetch);
  REQUIRE(near.has_value());
  REQUIRE(near->entries.size() == 1);
  CHECK(near->entries[0].station.id == id<Coops>("8771972"));
  // --near with --type: the nearest of those types.
  const auto nearest_prediction = cli::select_stations<Coops>(
      coops,
      cli::Near{
          .point = core::Location::make({.lat = 29.0, .lon = -95.0}).value(),
          .radius = std::nullopt},
      cli::offers_anything<Coops>(),
      core::TypeSet{core::StationType::coops_predictions}, "the catalog",
      cli::HelpTopic::fetch);
  REQUIRE(nearest_prediction.has_value());
  REQUIRE(nearest_prediction->entries.size() == 1);
  CHECK(nearest_prediction->entries[0].station.id == id<Coops>("8769858"));

  const auto too_far = cli::select_stations<Coops>(
      coops,
      cli::Near{.point = core::Location::make({.lat = 0.0, .lon = 0.0}).value(),
                .radius = core::Length::in(10.0, core::LengthUnit::kilometer)},
      cli::offers_anything<Coops>(), all<Coops>, "the catalog",
      cli::HelpTopic::fetch);
  REQUIRE(too_far.has_value());
  CHECK(too_far->entries.empty());
}

TEST_CASE("select_stations: --near measures on the WGS 84 mean radius",
          "[cli][selection][regression]") {
  // San Luis Pass (29.095, -95.1133) is 15.2607362 km from (29, -95) on a
  // sphere of 6371 km and 15.2607572 km on the mean radius of 6371.0088 km
  // (decision 71). A radius between the two now leaves it out.
  const auto coops = catalog<Coops>("io/station_catalog/coops_lists.json");
  const auto near = [&coops](double radius_km) {
    return cli::select_stations<Coops>(
        coops,
        cli::Near{
            .point = core::Location::make({.lat = 29.0, .lon = -95.0}).value(),
            .radius = core::Length::in(radius_km, core::LengthUnit::kilometer)},
        cli::offers_anything<Coops>(), all<Coops>, "the catalog",
        cli::HelpTopic::fetch);
  };
  const auto inside = near(15.26076);
  REQUIRE(inside.has_value());
  REQUIRE(inside->entries.size() == 1);
  CHECK(inside->entries[0].station.id == id<Coops>("8771972"));
  const auto between = near(15.2607467);
  REQUIRE(between.has_value());
  CHECK(between->entries.empty());
}

TEST_CASE("BoundingBox: its bounds", "[cli][selection]") {
  CHECK(not cli::BoundingBox::make(-80.0, 25.0, -90.0, 31.0));
  CHECK(not cli::BoundingBox::make(-90.0, 31.0, -80.0, 25.0));
  CHECK(not cli::BoundingBox::make(-190.0, 25.0, -80.0, 31.0));
  const auto box = box_of(-90.0, 25.0, -80.0, 31.0);
  CHECK(
      box.contains(core::Location::make({.lat = 30.0, .lon = -87.0}).value()));
  CHECK(not box.contains(
      core::Location::make({.lat = 32.0, .lon = -87.0}).value()));
}

// ---- the plan and the memory bound ------------------------------------------

namespace {

/// fetch's estimate of one station's request.
template <class P, class F>
std::uint64_t estimate_for(const F& f, std::string_view id) {
  return mov::fetch::estimated_samples(
      cli::request_for(core::StationId<P>::make(id).value(), f));
}
std::uint64_t estimate(const cli::CoopsFetch& f) {
  return estimate_for<Coops>(f, "8729840");
}
std::uint64_t estimate(const cli::UsgsFetch& f) {
  return estimate_for<Usgs>(f, "USGS-01646500");
}
std::uint64_t estimate(const cli::NdbcFetch& f) {
  return estimate_for<Ndbc>(f, "42040");
}

}  // namespace

TEST_CASE("estimated_samples: the range over the cadence, by columns",
          "[cli][fetch_plan]") {
  const auto day = range("2026-10-01T00:00:00Z", "2026-10-02T00:00:00Z");
  const auto coops = [&](std::string_view product,
                         std::optional<std::string_view> interval,
                         std::optional<cc::Datum> datum) {
    return estimate(cli::CoopsFetch{.selection = cli::StationList<Coops>{},
                                    .types = all<Coops>,
                                    .choice = choice(product, interval, datum),
                                    .range = day});
  };
  CHECK(coops("water_level", std::nullopt, cc::Datum::msl) == 240);
  CHECK(coops("water_level", "1m", cc::Datum::msl) == 1440);
  CHECK(coops("observed_vs_predicted", "1h", cc::Datum::msl) == 48);
  CHECK(coops("wind_speed", std::nullopt, std::nullopt) == 720);
  CHECK(estimate(cli::NdbcFetch{.selection = cli::StationList<Ndbc>{},
                                .types = all<Ndbc>,
                                .range = day,
                                .columns = {}}) == 144 * 14);
  const auto days =
      core::DayRange::make(
          std::chrono::local_days{std::chrono::year{2026} / 9 / 1},
          std::chrono::local_days{std::chrono::year{2026} / 10 / 1})
          .value();
  CHECK(estimate(cli::UsgsFetch{
            .selection = cli::StationList<Usgs>{},
            .types = all<Usgs>,
            .query = cli::UsgsDailyQuery{
                .series =
                    cu::DailyByParameter{
                        .parameter = cu::ParameterCode::make("00060").value(),
                        .statistic = cu::StatisticId::mean(),
                        .sublocation = std::nullopt},
                .days = days}}) == 30);
  // A partial last step still counts.
  CHECK(estimate(cli::CoopsFetch{
            .selection = cli::StationList<Coops>{},
            .types = all<Coops>,
            .choice = choice("air_gap", std::nullopt, std::nullopt),
            .range = range("2026-10-01T00:00:00Z", "2026-10-01T00:07:00Z")}) ==
        2);
}

TEST_CASE("check_memory: the bound, saturating", "[cli][fetch_plan]") {
  CHECK(cli::check_memory(100, 10, 1000).has_value());
  const auto over = cli::check_memory(100, 11, 1000);
  REQUIRE(not over.has_value());
  CHECK(over.error().code == cli::UsageErrc::too_many_samples);
  CHECK(over.error().expected.find("1100") != std::string::npos);
  CHECK(not cli::check_memory(UINT64_MAX, 2, UINT64_MAX - 1).has_value());
}

// ---- what a fetch writes ----------------------------------------------------

// assemble itself is io's (tests/io/test_series_table.cpp); the CLI words
// its errors.
TEST_CASE("describe: why the fetched stations do not make one table",
          "[cli][describe][series_output]") {
  const core::StationKey b = file_station("B").id;
  const auto check = [&](const io::AssembleError& error, std::string_view code,
                         std::string_view message) {
    const cli::Diagnostic d = cli::describe(error);
    CHECK(d.severity == cli::Severity::error);
    CHECK(d.code == code);
    CHECK(d.message == message);
    CHECK(d.subject == "B");
  };
  check(io::DuplicateQuantity{.station = b,
                              .quantity = core::Quantity::wind_speed},
        "duplicate_quantity",
        "station B: it has two wind_speed series, and a table holds one "
        "series of a quantity at each station");
  const core::StationKey a = file_station("A").id;
  check(
      io::QuantityConflict{
          .station = b, .token = "gage_height", .first_station = a},
      "quantity_conflict",
      "station B: its gage_height is another quantity than the gage_height "
      "at station A (another standard name or label), and a table holds one "
      "quantity of each name");
  check(io::DatumConflict{.station = b,
                          .quantity = core::Quantity::water_level,
                          .found = core::VerticalDatum::navd88,
                          .first_station = a,
                          .expected = core::VerticalDatum::mllw},
        "datum_conflict",
        "station B: its water_level is NAVD88 here and MLLW at station A, "
        "and a table names one datum for each quantity");
  check(io::DatumConflict{.station = b,
                          .quantity = core::Quantity::water_level,
                          .found = std::nullopt,
                          .first_station = a,
                          .expected = core::VerticalDatum::stnd},
        "datum_conflict",
        "station B: its water_level is without a datum here and STND at "
        "station A, and a table names one datum for each quantity");
  check(io::UnitConflict{.station = b,
                         .quantity = core::Quantity::water_level,
                         .found = core::parse_unit("m/s"),
                         .first_station = a,
                         .expected = core::parse_unit("m")},
        "unit_conflict",
        "station B: its water_level is in m/s here and in m at station A, "
        "and the one does not convert to the other");
  check(io::UnitConflict{.station = b,
                         .quantity = core::Quantity::water_level,
                         .found = core::parse_unit("ft"),
                         .first_station = a,
                         .expected = std::nullopt},
        "unit_conflict",
        "station B: its water_level is in ft here and without a unit at "
        "station A, and the one does not convert to the other");
  const cli::Diagnostic table =
      cli::describe(io::AssembleError{core::TableError{
          core::StationError{.station = core::StationIndex{1},
                             .fault = core::DuplicateStationId{}}}});
  CHECK(table.code == "table");
  CHECK(table.message ==
        "the stations' series do not make one table (an internal error)");
  CHECK(table.subject.empty());
}

TEST_CASE("columns_of: the columns a request names", "[cli][fetched]") {
  io::Part part;
  REQUIRE(part.insert(series(core::Quantity::wind_speed, "m/s",
                             {"2026-10-01T00:00:00Z"}, {5.0})));
  REQUIRE(part.insert(series(core::Quantity::air_pressure, "hPa",
                             {"2026-10-01T00:00:00Z"}, {1010.0})));
  CHECK(cli::columns_of(part, {}).size() == 2);
  const std::vector<core::QuantityId> wanted{
      core::QuantityId{core::Quantity::air_pressure},
      core::QuantityId{core::Quantity::wave_height}};
  const auto some = cli::columns_of(part, wanted);
  REQUIRE(some.size() == 1);
  CHECK(some[0].meta().quantity() ==
        core::QuantityId{core::Quantity::air_pressure});
  CHECK(cli::has_samples(some));
  CHECK(
      not cli::has_samples(std::vector<core::TimeSeries>{core::TimeSeries{}}));
}

// ---- station lists ----------------------------------------------------------

TEST_CASE("format_station_list: a name is no formula in a CSV",
          "[cli][stations][regression]") {
  const auto coops = catalog<Coops>("io/station_catalog/coops_lists.json");
  io::CatalogEntry<Coops> entry = *coops.find(id<Coops>("8769858"));
  entry.station.name = core::StationText::make("=1+1").value();
  const std::vector<io::CatalogEntry<Coops>> entries{entry};
  const auto csv = cli::format_station_list<Coops>(coops.header(), entries,
                                                   cli::ListFormat::csv);
  REQUIRE(csv.has_value());
  CHECK(csv->contains("\n8769858,'=1+1,29.812700,"));
}

TEST_CASE("format_station_list: text, CSV and a catalog", "[cli][stations]") {
  const auto coops = catalog<Coops>("io/station_catalog/coops_lists.json");
  // Pensacola, East Sabine Lake (predictions only), San Luis Pass.
  const std::vector<io::CatalogEntry<Coops>> entries{
      *coops.find(id<Coops>("8729840")), *coops.find(id<Coops>("8769858")),
      *coops.find(id<Coops>("8771972"))};
  const auto csv = cli::format_station_list<Coops>(coops.header(), entries,
                                                   cli::ListFormat::csv);
  REQUIRE(csv.has_value());
  CHECK(*csv ==
        "id,name,latitude,longitude,types\n"
        "8729840,Pensacola,30.404400,-87.211200,"
        "\"noaa_coops.water_level,noaa_coops.met\"\n"
        "8769858,East Sabine Lake,29.812700,-93.862100,noaa_coops.predictions\n"
        "8771972,San Luis Pass,29.095000,-95.113300,"
        "\"noaa_coops.water_level,noaa_coops.met\"\n");
  const auto text = cli::format_station_list<Coops>(coops.header(), entries,
                                                    cli::ListFormat::text);
  REQUIRE(text.has_value());
  CHECK(*text ==
        "8729840    30.40440    -87.21120  "
        "noaa_coops.water_level,noaa_coops.met  "
        "Pensacola\n"
        "8769858    29.81270    -93.86210  noaa_coops.predictions              "
        "   "
        "East Sabine Lake\n"
        "8771972    29.09500    -95.11330  "
        "noaa_coops.water_level,noaa_coops.met  "
        "San Luis Pass\n");
  const auto json = cli::format_station_list<Coops>(coops.header(), entries,
                                                    cli::ListFormat::json);
  REQUIRE(json.has_value());
  const auto back =
      io::parse_station_catalog(*json, utc("2026-10-16T00:00:00Z"), {});
  REQUIRE(back.has_value());
  CHECK(std::get<io::Catalog<Coops>>(back->value).size() == 3);
}

TEST_CASE("types_text: a station's type tokens, by provider",
          "[cli][stations]") {
  const auto coops = catalog<Coops>("io/station_catalog/coops_lists.json");
  CHECK(cli::types_text(*coops.find(id<Coops>("8729840"))) ==
        "noaa_coops.water_level,noaa_coops.met");
  CHECK(cli::types_text(*coops.find(id<Coops>("8517986"))) ==
        "noaa_coops.air_gap");
  CHECK(cli::types_text(*coops.find(id<Coops>("8769858"))) ==
        "noaa_coops.predictions");
  const auto ndbc = catalog<Ndbc>("io/station_catalog/ndbc.json");
  CHECK(cli::types_text(*ndbc.find(id<Ndbc>("41001"))) == "ndbc.buoy");
  CHECK(cli::types_text(*ndbc.find(id<Ndbc>("BURL1"))) == "ndbc.fixed");
  const auto usgs = catalog<Usgs>("io/station_catalog/usgs.json");
  CHECK(cli::types_text(*usgs.find(id<Usgs>("USGS-07010000"))) ==
        "usgs.stream");
}

TEST_CASE("has_any_type: a station of any of the types", "[cli][stations]") {
  using core::StationType;
  using core::TypeSet;
  const auto coops = catalog<Coops>("io/station_catalog/coops_lists.json");
  const auto& pensacola = *coops.find(id<Coops>("8729840"));
  const auto& sabine = *coops.find(id<Coops>("8769858"));
  CHECK(cli::has_any_type(pensacola, TypeSet{StationType::coops_met}));
  CHECK(cli::has_any_type(
      pensacola, {StationType::coops_air_gap, StationType::coops_water_level}));
  CHECK(not cli::has_any_type(pensacola,
                              TypeSet{StationType::coops_predictions}));
  CHECK(cli::has_any_type(sabine, TypeSet{StationType::coops_predictions}));
  CHECK(not cli::has_any_type(sabine, TypeSet{}));
}

TEST_CASE("a station of no type lists '-' for its types", "[cli][stations]") {
  // Only a CO-OPS station can have none: subordinate predictions only.
  const auto coops = catalog<Coops>("io/station_catalog/coops_lists.json");
  auto subordinate = *coops.find(id<Coops>("8769858"));
  subordinate.caps.predictions = cc::Predictions::hilo_only;
  CHECK(cli::types_text(subordinate).empty());
  const auto text = cli::format_station_list<Coops>(
      coops.header(), std::span{&subordinate, 1}, cli::ListFormat::text);
  REQUIRE(text.has_value());
  CHECK(*text == "8769858    29.81270    -93.86210  -  East Sabine Lake\n");
  const auto show = cli::format_station_show<Coops>(coops.header(), subordinate,
                                                    cli::ListFormat::text);
  REQUIRE(show.has_value());
  CHECK(show->find("types:    (none)\n") != std::string::npos);
}

TEST_CASE("format_station_show: a prediction-only station's datums",
          "[cli][stations]") {
  // No observed series: STND only when its table lists it, and MSL alone
  // without a table.
  const auto coops = catalog<Coops>("io/station_catalog/coops_lists.json");
  auto sabine = *coops.find(id<Coops>("8769858"));
  const auto show = [&] {
    const auto text = cli::format_station_show<Coops>(coops.header(), sabine,
                                                      cli::ListFormat::text);
    REQUIRE(text.has_value());
    return *text;
  };
  const std::string with_table = show();
  CHECK(with_table.find("products: predictions\n") != std::string::npos);
  CHECK(with_table.find("datums:   stnd mhhw mhw mtl msl mlw mllw navd88\n") !=
        std::string::npos);
  sabine.caps.datums = std::nullopt;
  const std::string without = show();
  CHECK(without.find("products: predictions\n") != std::string::npos);
  CHECK(without.find("datums:   msl\n") != std::string::npos);
}

TEST_CASE("stations --help names every station type", "[cli][stations]") {
  // Under each provider by name: `--type` takes the name or the whole token
  // (decision 116).
  const auto help = mov::test::CliHarness{}.run({"stations", "--help"});
  REQUIRE(help.code == 0);
  // The --type paragraph, as words.
  const auto from = help.out.find("  --type ");
  REQUIRE(from != std::string::npos);
  const auto to = help.out.find("\n  --", from + 1);
  std::string paragraph = help.out.substr(from, to - from);
  // Only the letters and '_' of a token: the rest separates words.
  const auto separates = [](char c) {
    const bool in_token = (c >= 'a' and c <= 'z') or c == '_';
    return not in_token;
  };
  std::ranges::replace_if(paragraph, separates, ' ');
  std::set<std::string, std::less<>> words;
  for (const auto word : paragraph | std::views::split(' ')) {
    words.emplace(word.begin(), word.end());
  }
  for (const core::StationTypeInfo& type : core::station_type_table) {
    INFO(type.token);
    CHECK((words.contains(core::name_of(type.type)) or
           not core::is_served(type.source)));
  }
}

TEST_CASE("format_station_show: what a station offers", "[cli][stations]") {
  const auto coops = catalog<Coops>("io/station_catalog/coops_lists.json");
  const auto* pensacola = coops.find(id<Coops>("8729840"));
  REQUIRE(pensacola != nullptr);
  const auto text = cli::format_station_show<Coops>(coops.header(), *pensacola,
                                                    cli::ListFormat::text);
  REQUIRE(text.has_value());
  CHECK(text->find("station:  8729840\n") != std::string::npos);
  CHECK(text->find("types:    noaa_coops.water_level,noaa_coops.met\n") !=
        std::string::npos);
  CHECK(text->find("water_level") != std::string::npos);
  CHECK(text->find("wind_speed") != std::string::npos);
  CHECK(text->find("datums:   stnd mhhw mhw mtl msl mlw mllw navd88\n") !=
        std::string::npos);
  CHECK(text->find("air_gap") == std::string::npos);
}

// ---- describe and run -------------------------------------------------------

TEST_CASE("token: fetch errors by alternative", "[cli][describe]") {
  CHECK(cli::token(mov::fetch::Error{mov::fetch::NoData{}}) == "fetch.no_data");
  CHECK(cli::token(mov::fetch::Error{core::Cancelled{}}) == "fetch.cancelled");
}

TEST_CASE("run: the network commands need the Qt build", "[cli][run]") {
  const auto r = mov::test::CliHarness{}.run(
      {"fetch", "ndbc", "--station", "41002", "--start", "2026-10-01T00:00:00Z",
       "--end", "2026-10-02T00:00:00Z", "-o", "x.csv"});
  CHECK(r.code == 2);
  CHECK(r.err.find("fetch' needs the network") != std::string::npos);
  CHECK(r.out.empty());
}
