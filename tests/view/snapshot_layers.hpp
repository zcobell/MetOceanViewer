// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The shipped station snapshots (data/stations) as the map's catalog layers:
// for the tests and the benchmarks over real stations.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/mercator.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/pick.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/station_payload.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/type_visibility.hpp"
#include "view_test_support.hpp"

namespace mov::test::view {

[[nodiscard]] inline ShownCatalog snapshot(const char* provider) {
  return snapshot_file(std::filesystem::path{MOV_TEST_REPO_DIR} / "data" /
                       "stations" / (std::string{provider} + ".json.gz"));
}

[[nodiscard]] inline mov::view::StationPayload payload_of(
    const ShownCatalog& catalog) {
  return std::visit(
      [](const auto& c) { return mov::view::build_station_payload(c).payload; },
      catalog);
}

/// Every type there is, the hidden ones too.
[[nodiscard]] inline core::TypeSet all_types() {
  return std::ranges::fold_left(core::app_station_types, core::TypeSet{},
                                [](core::TypeSet all, core::StationType t) {
                                  return all | core::TypeSet{t};
                                });
}

/// The three networks' catalogs, and their payloads: what the layers refer to.
struct SnapshotPayloads {
  ShownCatalog coops_catalog = snapshot("noaa_coops");
  ShownCatalog usgs_catalog = snapshot("usgs");
  ShownCatalog ndbc_catalog = snapshot("ndbc");
  mov::view::StationPayload coops = payload_of(coops_catalog);
  mov::view::StationPayload usgs = payload_of(usgs_catalog);
  mov::view::StationPayload ndbc = payload_of(ndbc_catalog);

  /// Where the CO-OPS station `id` is; REQUIREs that there is one.
  [[nodiscard]] core::MercatorPoint place_of(std::string_view id) const {
    const auto made = core::StationId<Coops>::make(id);
    REQUIRE(made.has_value());
    const auto* const entry =
        std::get<io::Catalog<Coops>>(coops_catalog).find(*made);
    REQUIRE(entry != nullptr);
    return core::to_mercator(entry->station.location);
  }
  [[nodiscard]] static mov::view::StationRef ref_of(std::string_view id) {
    const auto made = core::StationId<Coops>::make(id);
    REQUIRE(made.has_value());
    return mov::view::CatalogRef<Coops>{.id = *made};
  }

  /// The four catalog layers, top first.
  [[nodiscard]] std::array<mov::view::PickLayer, 4> layers(
      core::TypeSet shown = mov::view::default_shown_types) const {
    using Layer = mov::view::CatalogLayer;
    const auto layer = [shown](const mov::view::StationPayload& p, Layer l) {
      return mov::view::PickLayer{mov::view::CatalogPickLayer{
          .payload = p, .shown = shown, .layer = l}};
    };
    return {layer(coops, Layer::coops_gauges), layer(ndbc, Layer::ndbc),
            layer(usgs, Layer::usgs), layer(coops, Layer::coops_predictions)};
  }
};

}  // namespace mov::test::view
