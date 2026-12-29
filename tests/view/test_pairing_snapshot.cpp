// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What is asked of the gauges that we ship, and runs beside them
// (mov/view/observed_choice.hpp, mov/view/pairing.hpp).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <ranges>
#include <tuple>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/must.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/station_ref.hpp"
#include "pairing_support.hpp"
#include "snapshot_gauges.hpp"
#include "snapshot_layers.hpp"

namespace core = mov::core;
namespace io = mov::io;
namespace t = mov::test::pairing;
namespace view = mov::view;

using core::Quantity;
using mov::test::view::Coops;
using mov::test::view::Usgs;
using view::Offer;

namespace {

/// 12 September 2008.
const core::TimeRange ike = [] {
  const std::chrono::sys_days day{std::chrono::year{2008} / 9 / 12};
  return core::TimeRange::make(day, day + std::chrono::days{1}).value();
}();

}  // namespace

TEST_CASE("something is asked exactly of a gauge that offers it",
          "[view][observed]") {
  const auto quantities =
      std::views::iota(0, static_cast<int>(Quantity::difference) + 1) |
      std::views::transform(
          [](int q) { return view::GaugeSeries{static_cast<Quantity>(q)}; });
  const auto agree_on = []<class P>(const io::Catalog<P>& catalog,
                                    const view::GaugeSeries& series) {
    return std::ranges::all_of(
        // Enough of them: the whole of USGS takes seconds in a debug build.
        catalog.entries() | std::views::take(1500),
        [&](const io::CatalogEntry<P>& gauge) {
          // In 2008, when many did not have it yet.
          const view::TimeAsked time{.range = ike,
                                     .listed = catalog.header().generated};
          const bool offers =
              view::ObservedOf<P>::offer(gauge.caps, series, time) !=
              Offer{view::NotOffered{}};
          return offers == view::ObservedOf<P>::choice(gauge, series, time, {})
                               .has_value() and
                 (not offers or view::ObservedOf<P>::has(series));
        });
  };
  const auto agree = [&](const auto& catalog) {
    return std::ranges::all_of(quantities,
                               [&](const view::GaugeSeries& series) {
                                 return agree_on(catalog, series);
                               }) and
           agree_on(catalog, view::GaugeSeries{view::PredictedTide{}});
  };
  for (const char* const network : {"noaa_coops", "usgs", "ndbc"}) {
    CAPTURE(network);
    CHECK(std::visit(agree, mov::test::view::snapshot(network)));
  }
}

TEST_CASE("a run at every CO-OPS water level gauge pairs with CO-OPS",
          "[view][pairing][snapshot]") {
  view::PairingInputs inputs{.gauges = mov::test::view::snapshot_gauges()};
  std::vector<core::Location> places;
  const io::Catalog<Coops>& catalog =
      t::installed_of<Coops>(inputs.gauges).catalog();
  for (const auto& gauge : catalog.entries()) {
    if (view::ObservedOf<Coops>::offer(
            gauge.caps, Quantity::water_level,
            {.range = ike, .listed = catalog.header().generated}) ==
        Offer{view::Offered{}}) {
      places.push_back(gauge.station.location);
    }
  }
  inputs.layers.push_back(t::run(1, places));
  std::size_t with_a_twin = 0;
  const std::variant<view::PairedBy, view::NotThen> possible{
      view::PairedBy::possible_gauge};
  for (std::uint32_t i = 0; i < places.size(); ++i) {
    const std::vector<view::Nearby> reach =
        view::within_reach(inputs, t::station(1, i), t::water_level);
    REQUIRE_FALSE(reach.empty());
    REQUIRE(view::pairing_of(inputs, t::station(1, i), t::water_level) ==
            view::Pairing{view::Paired{.station = reach.front().station,
                                       .distance = reach.front().distance,
                                       .by = view::PairedBy::known_gauge,
                                       .against = t::water_level}});
    REQUIRE(
        std::holds_alternative<view::CatalogRef<Coops>>(reach.front().station));
    with_a_twin += std::ranges::contains(reach, possible, &view::Nearby::as);
  }
  // NDBC lists many of them again (docs/phase6-design.md section 3.4).
  CHECK(with_a_twin > 100);
}

TEST_CASE("the shipped sites are paired by the time of the run",
          "[view][pairing][snapshot]") {
  // From the review of P9: 26 m from USGS-02291001, which began in 2013, is one
  // that covers 2007 to 2014.
  view::PairingInputs inputs{.gauges = mov::test::view::snapshot_gauges()};
  const auto* const site = t::installed_of<Usgs>(inputs.gauges)
                               .catalog()
                               .find(t::usgs("USGS-02291001").id);
  REQUIRE(site != nullptr);
  inputs.layers = {t::run_in(2008, 1, {site->station.location}),
                   t::run_in(2020, 2, {site->station.location})};
  const auto partner = [&inputs](std::uint32_t run) {
    return std::get<view::Paired>(mov::test::must(view::pairing_of(
                                      inputs, t::station(run), t::water_level)))
        .station;
  };
  CHECK(partner(1) == view::StationRef{t::usgs("USGS-02291000")});
  CHECK(partner(2) == view::StationRef{t::usgs("USGS-02291001")});
}

TEST_CASE("at Brazos Santiago Pass a run on NAVD88 is paired with CO-OPS",
          "[view][pairing][snapshot][datum]") {
  // The site has gage heights since June 2024; the CO-OPS gauge 7 m away has
  // NAVD88 (decision 157).
  view::PairingInputs inputs{.gauges = mov::test::view::snapshot_gauges()};
  const auto* const site = t::installed_of<Usgs>(inputs.gauges)
                               .catalog()
                               .find(t::usgs("USGS-08474395").id);
  REQUIRE(site != nullptr);
  const std::vector<core::Location> place{site->station.location};
  inputs.layers = {
      t::run_in(2025, 1, place, {t::level(core::VerticalDatum::navd88)}),
      t::run_in(2025, 2, place)};
  const auto pair = [&inputs](std::uint32_t run) {
    return std::get<view::Paired>(mov::test::must(
        view::pairing_of(inputs, t::station(run), t::water_level)));
  };
  CHECK(pair(1).station == view::StationRef{t::coops("8779749")});
  CHECK(pair(1).nearest_with ==
        view::RunDatum::of(core::VerticalDatum::navd88));
  CHECK(pair(2).station == view::StationRef{t::usgs("USGS-08474395")});
  CHECK(pair(2).nearest_with == std::nullopt);
}
