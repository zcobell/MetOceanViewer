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
      std::views::transform([](int q) { return static_cast<Quantity>(q); });
  const auto agree = [&]<class P>(const io::Catalog<P>& catalog) {
    return std::ranges::all_of(quantities, [&](Quantity quantity) {
      return std::ranges::all_of(
          // Enough of them: the whole of USGS takes seconds in a debug build.
          catalog.entries() | std::views::take(1500),
          [&](const io::CatalogEntry<P>& gauge) {
            // In 2008, when many did not have it yet.
            const view::TimeAsked time{.range = ike,
                                       .listed = catalog.header().generated};
            const bool offers =
                view::ObservedOf<P>::offer(gauge.caps, quantity, time) !=
                Offer{view::NotOffered{}};
            return offers ==
                       view::ObservedOf<P>::choice(gauge, quantity, time, {})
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
                                       .by = view::PairedBy::known_gauge}});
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
