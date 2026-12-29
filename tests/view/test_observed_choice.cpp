// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What is asked of a gauge that a run is compared with
// (mov/view/observed_choice.hpp; docs/phase6-design.md section 3.4).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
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
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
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
#include "snapshot_layers.hpp"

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

template <class P>
std::optional<view::MemberChoice> asked(const io::Catalog<P>& of,
                                        Quantity quantity,
                                        const view::WantedDatum& wanted = {}) {
  return view::observed_choice(of.entries().front(), quantity, wanted);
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
  CHECK(datum({.run = VerticalDatum::navd88}) ==
        std::pair{cc::Datum::navd88, DatumBy::follows_run});
  CHECK(datum({.run = VerticalDatum::msl}) ==
        std::pair{cc::Datum::msl, DatumBy::follows_run});
  // The station does not have it, or no CO-OPS station does.
  CHECK(datum({.run = VerticalDatum::mhw}) ==
        std::pair{cc::Datum::msl, DatumBy::by_default});
  CHECK(datum({.run = VerticalDatum::ngvd29}) ==
        std::pair{cc::Datum::msl, DatumBy::by_default});
  // The user's own is never changed.
  CHECK(datum({.picked = cc::Datum::mllw, .run = VerticalDatum::navd88}) ==
        std::pair{cc::Datum::mllw, DatumBy::user});
  CHECK(datum({.picked = cc::Datum::mhw, .run = VerticalDatum::navd88}) ==
        std::pair{cc::Datum::navd88, DatumBy::follows_run});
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

TEST_CASE("USGS: the parameter on the run's datum, else the site's first",
          "[view][observed][usgs]") {
  const io::Catalog<Usgs> all = site_with({"00060", "00065", "62619", "62620"});
  const auto of = [](const io::Catalog<Usgs>& catalog,
                     std::optional<VerticalDatum> run) {
    const auto choice = std::get<view::UsgsChoice>(
        must(asked(catalog, Quantity::water_level, {.run = run})));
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

TEST_CASE("NDBC: the column of the quantity, which it may not have",
          "[view][observed]") {
  const io::Catalog<Ndbc> buoys = catalog_from_text<Ndbc>(t::catalog_of(
      "ndbc", "ndbc", {{.id = "42040", .place = t::at(29, -88)}}));
  const auto& buoy = buoys.entries().front();
  CHECK(view::ObservedOf<Ndbc>::offer(buoy.caps, Quantity::wind_speed) ==
        Offer::maybe);
  const view::MemberChoice waves = must(asked(buoys, Quantity::wave_height));
  CHECK(waves == view::MemberChoice{view::NdbcChoice{
                     .station = buoy.station.id,
                     .column = view::NdbcColumn::wave_height}});
  CHECK(asked(buoys, Quantity::discharge) == std::nullopt);
  CHECK(view::ObservedOf<Ndbc>::offer(buoy.caps, Quantity::discharge) ==
        Offer::no);
}

TEST_CASE("something is asked exactly of a gauge that offers it",
          "[view][observed]") {
  const auto quantities =
      std::views::iota(0, static_cast<int>(Quantity::difference) + 1) |
      std::views::transform([](int q) { return static_cast<Quantity>(q); });
  const auto agree = [&]<class P>(const io::Catalog<P>& catalog) {
    return std::ranges::all_of(quantities, [&](Quantity quantity) {
      return std::ranges::all_of(
          // Enough of them: the whole of USGS takes seconds in a debug build.
          catalog.entries() | std::views::take(1500),
          [quantity](const io::CatalogEntry<P>& gauge) {
            const bool offers =
                view::ObservedOf<P>::offer(gauge.caps, quantity) != Offer::no;
            return offers == view::observed_choice(gauge, quantity, {})
                                 .has_value() and
                   (not offers or view::ObservedOf<P>::has(quantity));
          });
    });
  };
  for (const char* const network : {"noaa_coops", "usgs", "ndbc"}) {
    CAPTURE(network);
    CHECK(std::visit(agree, mov::test::view::snapshot(network)));
  }
}

TEST_CASE("a series that the user chose is theirs, also where it was chosen",
          "[view][observed][usgs]") {
  const auto today = std::chrono::sys_days{std::chrono::year{2026} / 12 / 18};
  const core::usgs::SiteSeries site = mov::test::usgs::site(
      {{.id = 'a', .code = "00065"}, {.id = 'b', .code = "62620"}});
  const view::MemberChoice followed =
      must(asked(site_with({"00065", "62620"}), Quantity::water_level,
                 {.run = VerticalDatum::navd88}));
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
