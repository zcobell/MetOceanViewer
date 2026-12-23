// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

#include "mov/core/enum_table.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/view/marker.hpp"

/// The map's station layers in draw order (docs/gui-design.md section 5.2):
/// which marker each draws, which station types it may show, and where it
/// sits in the stack. Pick ranks layers by this table. The map glue takes
/// each layer's marker kind and types from it, and the map's QML declares
/// the style layers in its order, bottom to top (a GUI test checks the
/// declarations against it), so the layer drawn on top is the one picked
/// first.
namespace mov::view {

/// The catalog station layers, topmost first.
enum class CatalogLayer : std::uint8_t {
  coops_gauges,
  ndbc,
  usgs,
  coops_predictions,
};
inline constexpr std::array every_catalog_layer{
    CatalogLayer::coops_gauges, CatalogLayer::ndbc, CatalogLayer::usgs,
    CatalogLayer::coops_predictions};

/// One row of the layer table.
struct CatalogLayerInfo {
  CatalogLayer layer;
  /// The provider whose catalog's source the layer draws: several layers
  /// may share one (CO-OPS gauges and predictions).
  core::DataSource source;
  MarkerKind marker;
  /// The types whose stations the layer may draw. It draws a station when
  /// the station's types meet these and the types the user shows.
  core::TypeSet types;
};

/// The catalog layers, topmost first: a layer's rank is its row. Every
/// station type is drawn by exactly one layer.
inline constexpr std::array catalog_layer_table{
    CatalogLayerInfo{.layer = CatalogLayer::coops_gauges,
                     .source = core::DataSource::noaa_coops,
                     .marker = MarkerKind::gauge,
                     .types = {core::StationType::coops_water_level,
                               core::StationType::coops_met,
                               core::StationType::coops_air_gap}},
    CatalogLayerInfo{
        .layer = CatalogLayer::ndbc,
        .source = core::DataSource::ndbc,
        .marker = MarkerKind::gauge,
        .types = {core::StationType::ndbc_buoy, core::StationType::ndbc_fixed}},
    CatalogLayerInfo{.layer = CatalogLayer::usgs,
                     .source = core::DataSource::usgs,
                     .marker = MarkerKind::gauge,
                     .types = {core::StationType::usgs_stream}},
    CatalogLayerInfo{.layer = CatalogLayer::coops_predictions,
                     .source = core::DataSource::noaa_coops,
                     .marker = MarkerKind::prediction,
                     .types = {core::StationType::coops_predictions}},
};

/// The layer's row.
[[nodiscard]] constexpr const CatalogLayerInfo& info(
    CatalogLayer layer) noexcept {
  return catalog_layer_table[static_cast<std::size_t>(layer)];
}

/// The rank every project layer shares: above every catalog layer, as
/// project stations are drawn at the top of the stack (section 5.2,
/// decision 108: a user's own stations are never hidden under the
/// catalogs). Among themselves, project layers keep the order they are
/// given to pick.
inline constexpr std::size_t project_layer_rank = 0;

/// Where a layer sits in the stack, counted from the top: 0 is drawn above
/// every other layer, and pick tries the lower ranks first. The catalog
/// layers follow the project layers, in the table's order.
[[nodiscard]] constexpr std::size_t rank_of(CatalogLayer layer) noexcept {
  return project_layer_rank + 1 + static_cast<std::size_t>(layer);
}

namespace detail {

[[nodiscard]] constexpr bool valid_layer_table() noexcept {
  // Each type in exactly one row.
  const bool partition =
      std::ranges::all_of(core::every_station_type, [](core::StationType type) {
        return std::ranges::count_if(catalog_layer_table,
                                     [type](const CatalogLayerInfo& row) {
                                       return row.types.contains(type);
                                     }) == 1;
      });
  return core::indexed_by_enumerator(catalog_layer_table,
                                     &CatalogLayerInfo::layer) and
         partition and
         std::ranges::none_of(catalog_layer_table,
                              [](const CatalogLayerInfo& row) {
                                return row.marker == MarkerKind::project;
                              });
}
static_assert(valid_layer_table());

}  // namespace detail

}  // namespace mov::view
