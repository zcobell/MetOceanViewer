// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What is asked of a gauge that a run is compared with
// (mov/view/observed_choice.hpp; docs/phase6-design.md section 3.4).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <concepts>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/must.hpp"
#include "mov/test/usgs_sites.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/query_state.hpp"
#include "pairing_support.hpp"

namespace core = mov::core;
namespace cc = mov::core::coops;
namespace io = mov::io;
namespace t = mov::test::pairing;
namespace view = mov::view;

using core::Quantity;
using core::VerticalDatum;
using mov::test::must;
using mov::test::usgs::by;
using mov::test::view::catalog_from_text;
using mov::test::view::Coops;
using mov::test::view::Ndbc;
using mov::test::view::Usgs;
using view::DatumBy;
using view::Offer;

namespace {

/// A CO-OPS station that says `says`.
io::Catalog<Coops> coops_that(std::string_view says) {
  return catalog_from_text<Coops>(t::catalog_of(
      "noaa_coops", "coops",
      {{.id = "8729840", .place = t::at(30, -87), .says = says}}));
}

/// A site with instantaneous series of `parameters`.
io::Catalog<Usgs> site_with(const std::vector<std::string>& parameters) {
  std::string says = R"({"series":[)";
  char id = '1';
  for (const std::string& parameter : parameters) {
    says += (id == '1' ? "" : ",");
    says += R"({"id":")" + std::string(32, id++) + R"(","parameter":")" +
            parameter +
            R"(","statistic":"00011","primary":true,"first":"2001-01-01"})";
  }
  says += "]}";
  return catalog_from_text<Usgs>(t::catalog_of(
      "usgs", "usgs",
      {{.id = "USGS-02378500", .place = t::at(30, -87), .says = says}}));
}

/// At any time.
template <class P>
view::TimeAsked any_time(const io::Catalog<P>& of) {
  return {.range = std::nullopt, .listed = of.header().generated};
}
/// In September of `year`.
template <class P>
view::TimeAsked september(const io::Catalog<P>& of, int year) {
  const std::chrono::sys_days first{std::chrono::year{year} / 9 / 1};
  return {
      .range =
          core::TimeRange::make(first, first + std::chrono::days{30}).value(),
      .listed = of.header().generated};
}

template <class P>
std::optional<view::ObservedChoice> choice_of(
    const io::Catalog<P>& of, const view::GaugeSeries& series,
    const view::TimeAsked& time, const view::WantedDatum& wanted = {}) {
  return view::ObservedOf<P>::choice(of.entries().front(), series, time,
                                     wanted);
}
template <class P>
std::optional<view::MemberChoice> asked(const io::Catalog<P>& of,
                                        const view::GaugeSeries& series,
                                        const view::WantedDatum& wanted = {}) {
  return choice_of(of, series, any_time(of), wanted)
      .transform([](const view::ObservedChoice& c) { return c.first; });
}
template <class P>
Offer offer_of(const io::Catalog<P>& of, Quantity quantity,
               const view::TimeAsked& time) {
  return view::ObservedOf<P>::offer(of.entries().front().caps, quantity, time);
}

/// A run's datum that a gauge can follow.
view::RunDatum on(VerticalDatum datum) {
  return must(view::RunDatum::of(datum));
}

/// The product, datum and who chose it, of what is asked at CO-OPS.
view::CoopsWish coops_wish(const std::optional<view::MemberChoice>& choice) {
  return std::get<view::CoopsChoice>(must(choice)).wish();
}

constexpr std::string_view on_four_datums =
    R"({"observed":["six_minute","hourly"],"met":["wind","air_pressure"],
        "predictions":"any_interval",
        "datums_offered":["MHHW","MSL","MLLW","NAVD88"],
        "datums":{"MHHW":0.195,"MLLW":-0.188,"NAVD88":-0.09}})";

}  // namespace

TEST_CASE("CO-OPS: a water level is asked for as choosing the gauge asks",
          "[view][observed]") {
  const std::string_view says = GENERATE(
      as<std::string_view>{}, on_four_datums, R"({"observed":["six_minute"]})",
      R"({"observed":["hourly"]})", R"({"observed":["one_minute"]})",
      R"({"observed":["six_minute"],"predictions":"hilo_only"})");
  CAPTURE(says);
  const io::Catalog<Coops> catalog = coops_that(says);
  CHECK(asked(catalog, Quantity::water_level) ==
        view::start_member(t::coops("8729840"), &catalog));
}

TEST_CASE("CO-OPS: the first datum that the gauge serves", "[view][observed]") {
  const io::Catalog<Coops> catalog = coops_that(on_four_datums);
  const auto datum = [&catalog](const view::WantedDatum& wanted) {
    const view::CoopsWish wish =
        coops_wish(asked(catalog, Quantity::water_level, wanted));
    return std::pair{wish.datum, wish.datum_by};
  };
  CHECK(datum({}) == std::pair{cc::Datum::msl, DatumBy::by_default});
  CHECK(datum({.runs = {on(VerticalDatum::navd88)}}) ==
        std::pair{cc::Datum::navd88, DatumBy::follows_run});
  CHECK(datum({.runs = {on(VerticalDatum::msl)}}) ==
        std::pair{cc::Datum::msl, DatumBy::follows_run});
  // The station does not have it, or no CO-OPS station does.
  CHECK(datum({.runs = {on(VerticalDatum::mhw)}}) ==
        std::pair{cc::Datum::msl, DatumBy::by_default});
  CHECK(datum({.runs = {on(VerticalDatum::ngvd29)}}) ==
        std::pair{cc::Datum::msl, DatumBy::by_default});
  // The first of the runs' that it serves.
  CHECK(datum({.runs = {on(VerticalDatum::ngvd29), on(VerticalDatum::mllw),
                        on(VerticalDatum::navd88)}}) ==
        std::pair{cc::Datum::mllw, DatumBy::follows_run});
  // The user's own is never changed.
  CHECK(
      datum({.picked = cc::Datum::mllw, .runs = {on(VerticalDatum::navd88)}}) ==
      std::pair{cc::Datum::mllw, DatumBy::user});
  CHECK(
      datum({.picked = cc::Datum::mhw, .runs = {on(VerticalDatum::navd88)}}) ==
      std::pair{cc::Datum::navd88, DatumBy::follows_run});
}

TEST_CASE("CO-OPS: hourly heights where there are none of six minutes",
          "[view][observed]") {
  const auto then = [](std::string_view says) {
    const io::Catalog<Coops> catalog = coops_that(says);
    return must(choice_of(catalog, Quantity::water_level,
                          september(catalog, 1992),
                          {.runs = {on(VerticalDatum::navd88)}}))
        .if_none;
  };
  const view::CoopsWish hourly = coops_wish(then(on_four_datums));
  CHECK(hourly.product == cc::ProductChoice{cc::ObservedVsPredicted{
                              .grid = cc::PairedGrid::hourly}});
  CHECK(hourly.datum == cc::Datum::navd88);
  CHECK(hourly.datum_by == DatumBy::follows_run);
  CHECK(coops_wish(then(R"({"observed":["six_minute","hourly"]})")).product ==
        cc::ProductChoice{cc::ObservedLevel{.series = cc::Observed::hourly}});
  CHECK(then(R"({"observed":["six_minute","one_minute"]})") == std::nullopt);
  CHECK(then(R"({"observed":["hourly","one_minute"]})") == std::nullopt);

  const io::Catalog<Coops> catalog = coops_that(on_four_datums);
  CHECK(must(choice_of(catalog, Quantity::wind_speed, any_time(catalog)))
            .if_none == std::nullopt);
}

TEST_CASE("CO-OPS: the measured level without its prediction",
          "[view][observed]") {
  const io::Catalog<Coops> catalog = coops_that(on_four_datums);
  const auto alone = [&catalog](const view::GaugeSeries& series) {
    return view::measured_alone(
        must(choice_of(catalog, series, any_time(catalog),
                       {.runs = {on(VerticalDatum::navd88)}})));
  };
  const view::ObservedChoice level = alone(Quantity::water_level);
  CHECK(coops_wish(level.first) ==
        view::CoopsWish{
            .product = cc::ObservedLevel{.series = cc::Observed::six_minute},
            .datum = cc::Datum::navd88,
            .datum_by = DatumBy::follows_run});
  CHECK(coops_wish(level.if_none).product ==
        cc::ProductChoice{cc::ObservedLevel{.series = cc::Observed::hourly}});
  // What has none stays as it is, and so does a prediction that is compared.
  for (const view::GaugeSeries& series :
       {view::GaugeSeries{Quantity::wind_speed},
        view::GaugeSeries{view::PredictedTide{}}}) {
    CHECK(alone(series) == choice_of(catalog, series, any_time(catalog),
                                     {.runs = {on(VerticalDatum::navd88)}}));
  }
}

TEST_CASE("CO-OPS: a meteorological product, when the station has it",
          "[view][observed]") {
  const io::Catalog<Coops> catalog = coops_that(on_four_datums);
  const auto met = [](cc::Met product) {
    return cc::ProductChoice{cc::Meteorological{
        .product = product, .interval = cc::MetInterval::six_minute}};
  };
  CHECK(coops_wish(asked(catalog, Quantity::wind_speed)).product ==
        met(cc::Met::wind));
  CHECK(coops_wish(asked(catalog, Quantity::wind_gust)).product ==
        met(cc::Met::wind));
  CHECK(coops_wish(asked(catalog, Quantity::air_pressure)).product ==
        met(cc::Met::air_pressure));
  CHECK(asked(catalog, Quantity::air_temperature) == std::nullopt);
}

TEST_CASE("CO-OPS: a prediction is no observation", "[view][observed]") {
  const io::Catalog<Coops> catalog = coops_that(t::predicts_only);
  CHECK(asked(catalog, Quantity::water_level) == std::nullopt);
  CHECK(asked(catalog, Quantity::water_level_prediction) == std::nullopt);
}

TEST_CASE("CO-OPS: the tide, where it is predicted at every interval",
          "[view][observed][tide]") {
  const auto tide = [](std::string_view says, const view::TimeAsked& time) {
    return choice_of(coops_that(says), view::PredictedTide{}, time,
                     {.runs = {on(VerticalDatum::navd88)}});
  };
  const view::TimeAsked long_ago = september(coops_that("{}"), 1900);
  const auto of = [&](std::string_view says) {
    const view::ObservedChoice choice = must(tide(says, long_ago));
    CHECK(choice.if_none == std::nullopt);
    const view::CoopsWish wish = coops_wish(choice.first);
    CHECK(wish.product == cc::ProductChoice{cc::PredictedLevel{
                              .interval = cc::PredictionInterval::six}});
    return std::pair{wish.datum, wish.datum_by};
  };
  CHECK(of(on_four_datums) ==
        std::pair{cc::Datum::navd88, DatumBy::follows_run});
  CHECK(of(t::predicts_only) == std::pair{cc::Datum::msl, DatumBy::by_default});
  CHECK(tide(R"({"predictions":"hilo_only"})", long_ago) == std::nullopt);
  CHECK(tide(t::observes_levels, long_ago) == std::nullopt);
}

TEST_CASE("USGS: the parameter on the run's datum, else the site's first",
          "[view][observed][usgs]") {
  const io::Catalog<Usgs> all = site_with({"00060", "00065", "62619", "62620"});
  const auto of = [](const io::Catalog<Usgs>& catalog,
                     std::optional<VerticalDatum> run) {
    view::WantedDatum wanted;
    if (run) {
      wanted.runs = {on(VerticalDatum::msl), on(*run)};
    }
    const auto choice = std::get<view::UsgsChoice>(
        must(asked(catalog, Quantity::water_level, wanted)));
    return std::pair{std::get<view::UsgsPending>(choice.series).wish,
                     choice.datum_by};
  };
  CHECK(of(all, std::nullopt) ==
        std::pair{std::optional{by("62620")}, DatumBy::by_default});
  CHECK(of(all, VerticalDatum::ngvd29) ==
        std::pair{std::optional{by("62619")}, DatumBy::follows_run});
  CHECK(of(all, VerticalDatum::navd88) ==
        std::pair{std::optional{by("62620")}, DatumBy::follows_run});
  CHECK(of(all, VerticalDatum::msl) ==
        std::pair{std::optional{by("62620")}, DatumBy::by_default});
  CHECK(of(site_with({"00060", "00065"}), VerticalDatum::navd88) ==
        std::pair{std::optional{by("00065")}, DatumBy::by_default});
}

TEST_CASE("USGS: only what the catalog lists", "[view][observed][usgs]") {
  const io::Catalog<Usgs> river = site_with({"00060"});
  CHECK(asked(river, Quantity::water_level) == std::nullopt);
  const auto discharge =
      std::get<view::UsgsChoice>(must(asked(river, Quantity::discharge)));
  CHECK(std::get<view::UsgsPending>(discharge.series).wish == by("00060"));
  CHECK(asked(river, Quantity::wind_speed) == std::nullopt);
}

TEST_CASE("USGS: the parameter and the sensor that have data then",
          "[view][observed][usgs][time]") {
  // As at USGS-02084472 and USGS-01481500.
  const io::Catalog<Usgs> site = catalog_from_text<Usgs>(t::catalog_of(
      "usgs", "usgs",
      {{.id = "USGS-02084472", .place = t::at(35, -77), .says = R"({"series":[
        {"id":"00000000000000000000000000000001","parameter":"62620",
         "statistic":"00011","primary":true,
         "first":"2023-01-02","last":"2023-02-19"},
        {"id":"00000000000000000000000000000002","parameter":"00065",
         "statistic":"00011","primary":true,
         "first":"2007-10-01","last":"2026-06-01"},
        {"id":"00000000000000000000000000000003","parameter":"00065",
         "statistic":"00011","primary":true,"sublocation":"Upstream",
         "first":"2023-10-10","last":"2026-10-14"},
        {"id":"00000000000000000000000000000004","parameter":"00060",
         "statistic":"00011","primary":false,
         "first":"1990-01-01","last":"2026-10-14"}]})"}}));
  const auto wish = [&site](int year) {
    const auto choice = std::get<view::UsgsChoice>(
        must(choice_of(site, Quantity::water_level, september(site, year),
                       {.runs = {on(VerticalDatum::navd88)}}))
            .first);
    return std::pair{must(std::get<view::UsgsPending>(choice.series).wish),
                     choice.datum_by};
  };
  const auto upstream = core::usgs::Sublocation::make("Upstream").value();
  const auto sensor = [&upstream](bool is_upstream) {
    return core::usgs::ByParameter{
        .parameter = by("00065").parameter,
        .sublocation = is_upstream ? std::optional{upstream} : std::nullopt};
  };
  CHECK(wish(2008) == std::pair{sensor(false), DatumBy::by_default});
  CHECK(wish(2025) == std::pair{sensor(true), DatumBy::by_default});
  // A month after the catalog: the sensor that still reported goes on.
  CHECK(wish(2027) == std::pair{sensor(true), DatumBy::by_default});
  // None has any then. The user chose the site: ask what it has at all.
  CHECK(wish(1999) == std::pair{by("62620"), DatumBy::follows_run});

  const auto days = [](std::chrono::sys_days first,
                       std::optional<std::chrono::sys_days> last) {
    return Offer{view::NotThen{
        .days =
            core::ValidRange::make({.first = first, .last = last}).value()}};
  };
  using std::chrono::year;
  CHECK(offer_of(site, Quantity::water_level, september(site, 2008)) ==
        Offer{view::Offered{}});
  // Of its series the one that comes nearest.
  CHECK(offer_of(site, Quantity::water_level, september(site, 1999)) ==
        days(year{2007} / 10 / 1, year{2026} / 6 / 1));
  CHECK(offer_of(site, Quantity::discharge, september(site, 2008)) ==
        Offer{view::NotOffered{}});
}

TEST_CASE("a gauge has a run's datum exactly where it is asked for on it",
          "[view][observed][datum]") {
  const auto agree = []<class P>(const io::Catalog<P>& of, Quantity quantity,
                                 VerticalDatum datum, bool has) {
    const view::TimeAsked time = september(of, 2020);
    const auto choice =
        must(choice_of(of, quantity, time, {.runs = {on(datum)}}));
    const DatumBy by = [&choice] {
      if constexpr (std::same_as<P, Coops>) {
        return std::get<view::CoopsChoice>(choice.first).wish().datum_by;
      } else {
        return std::get<view::UsgsChoice>(choice.first).datum_by;
      }
    }();
    return (by == DatumBy::follows_run) == has and
           view::ObservedOf<P>::has_datum(of.entries().front().caps, quantity,
                                          time, on(datum)) == has;
  };
  const io::Catalog<Coops> coops = coops_that(on_four_datums);
  CHECK(agree(coops, Quantity::water_level, VerticalDatum::navd88, true));
  CHECK(agree(coops, Quantity::water_level, VerticalDatum::mhw, false));
  CHECK(agree(coops, Quantity::water_level, VerticalDatum::ngvd29, false));
  const io::Catalog<Usgs> site = site_with({"00060", "00065", "62619"});
  CHECK(agree(site, Quantity::water_level, VerticalDatum::ngvd29, true));
  CHECK(agree(site, Quantity::water_level, VerticalDatum::navd88, false));
  CHECK(agree(site, Quantity::discharge, VerticalDatum::ngvd29, false));

  // NDBC's tide is above MLLW, and there is nothing to choose.
  const io::Catalog<Ndbc> buoys = catalog_from_text<Ndbc>(t::catalog_of(
      "ndbc", "ndbc", {{.id = "42040", .place = t::at(29, -88)}}));
  const auto tide_on = [&buoys](VerticalDatum datum) {
    return view::ObservedOf<Ndbc>::has_datum(buoys.entries().front().caps,
                                             Quantity::water_level,
                                             any_time(buoys), on(datum));
  };
  CHECK(tide_on(VerticalDatum::mllw));
  CHECK_FALSE(tide_on(VerticalDatum::msl));
}

TEST_CASE("USGS: a series that was silent for a few weeks still reports",
          "[view][observed][usgs][time]") {
  // The catalog is of 15 October 2026.
  const auto offered_in_2027 = [](std::string_view last) {
    const std::string says = std::format(
        R"({{"series":[{{"id":"00000000000000000000000000000001",
        "parameter":"00065","statistic":"00011","primary":true,
        "first":"2007-10-01","last":"{}"}}]}})",
        last);
    const io::Catalog<Usgs> site = catalog_from_text<Usgs>(t::catalog_of(
        "usgs", "usgs",
        {{.id = "USGS-02378500", .place = t::at(30, -87), .says = says}}));
    return offer_of(site, Quantity::water_level, september(site, 2027)) ==
           Offer{view::Offered{}};
  };
  static_assert(core::usgs_current_within == std::chrono::days{30});
  CHECK(offered_in_2027("2026-10-14"));
  CHECK(offered_in_2027("2026-09-15"));
  CHECK_FALSE(offered_in_2027("2026-09-14"));
}

TEST_CASE("NDBC: the column of the quantity, which it may not have",
          "[view][observed]") {
  const io::Catalog<Ndbc> buoys = catalog_from_text<Ndbc>(t::catalog_of(
      "ndbc", "ndbc", {{.id = "42040", .place = t::at(29, -88)}}));
  const auto& buoy = buoys.entries().front();
  CHECK_FALSE(view::ObservedOf<Ndbc>::catalog_knows);
  CHECK(offer_of(buoys, Quantity::wind_speed, september(buoys, 2005)) ==
        Offer{view::Offered{}});
  const view::MemberChoice waves = must(asked(buoys, Quantity::wave_height));
  CHECK(waves == view::MemberChoice{view::NdbcChoice{
                     .station = buoy.station.id,
                     .column = view::NdbcColumn::wave_height}});
  CHECK(asked(buoys, Quantity::discharge) == std::nullopt);
  CHECK(offer_of(buoys, Quantity::discharge, any_time(buoys)) ==
        Offer{view::NotOffered{}});
}

TEST_CASE("a series that the user chose is theirs, also where it was chosen",
          "[view][observed][usgs]") {
  const auto today = std::chrono::sys_days{std::chrono::year{2026} / 12 / 18};
  const core::usgs::SiteSeries site = mov::test::usgs::site(
      {{.id = 'a', .code = "00065"}, {.id = 'b', .code = "62620"}});
  const view::MemberChoice followed =
      must(asked(site_with({"00065", "62620"}), Quantity::water_level,
                 {.runs = {on(VerticalDatum::navd88)}}));
  const auto of = [](const view::MemberChoice& choice) {
    return std::get<view::UsgsChoice>(choice).datum_by;
  };
  REQUIRE(of(followed) == DatumBy::follows_run);
  const auto station = std::get<view::UsgsChoice>(followed).station;

  const view::MemberChoice listed =
      must(view::adopt_member(followed, station, site, today));
  CHECK(of(listed) == DatumBy::follows_run);
  // Nobody chose what stands in for a series that the site has not.
  const view::MemberChoice without = must(view::adopt_member(
      followed, station, mov::test::usgs::site({{.id = 'a', .code = "00065"}}),
      today));
  CHECK(of(without) == DatumBy::by_default);

  view::RequestState request{
      .station = view::StationChoice{std::get<view::UsgsChoice>(listed)}};
  const auto by_now = [&request] {
    return std::get<view::UsgsChoice>(request.station).datum_by;
  };
  const auto chosen =
      std::get<view::UsgsSeriesMenu>(std::get<view::UsgsChoice>(listed).series)
          .chosen_row();
  CHECK(view::choose_product(request, 99) == view::EditEffect::no_such_row);
  CHECK(by_now() == DatumBy::follows_run);
  CHECK(view::choose_product(request, must(chosen)) ==
        view::EditEffect::choice_changed);
  CHECK(by_now() == DatumBy::user);
  CHECK(view::choose_product(request, must(chosen)) ==
        view::EditEffect::unchanged);
}
