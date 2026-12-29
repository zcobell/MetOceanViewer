// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What is asked of the gauges that we ship, and runs beside them
// (mov/view/observed_choice.hpp, mov/view/pairing.hpp).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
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
#include "mov/io/station_catalog.hpp"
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
using view::Offer;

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

TEST_CASE("a run at every CO-OPS water level gauge pairs with CO-OPS",
          "[view][pairing][snapshot]") {
  view::PairingInputs inputs{.gauges = mov::test::view::snapshot_gauges()};
  std::vector<core::Location> places;
  for (const auto& gauge : std::get<view::SharedGauges<Coops>>(inputs.gauges)
                               ->catalog()
                               .entries()) {
    if (view::ObservedOf<Coops>::offer(gauge.caps, Quantity::water_level) ==
        view::Offer::yes) {
      places.push_back(gauge.station.location);
    }
  }
  inputs.layers.push_back(t::run(1, places));
  std::size_t with_a_twin = 0;
  for (std::uint32_t i = 0; i < places.size(); ++i) {
    const std::vector<view::Paired> reach =
        view::within_reach(inputs, t::station(1, i), t::water_level);
    REQUIRE_FALSE(reach.empty());
    REQUIRE(view::pairing_of(inputs, t::station(1, i), t::water_level) ==
            view::Pairing{reach.front()});
    REQUIRE(
        std::holds_alternative<view::CatalogRef<Coops>>(reach.front().station));
    with_a_twin += reach.back().by == view::PairedBy::possible_gauge ? 1U : 0U;
  }
  // NDBC lists many of them again (docs/phase6-design.md section 3.4).
  CHECK(with_a_twin > 100);
}
