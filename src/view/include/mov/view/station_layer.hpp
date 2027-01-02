// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>

#include "mov/core/enum_table.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/network_table.hpp"

/// The map's station layers in draw order (docs/gui-design.md section 5.2):
/// which marker each draws, which station types it may show, and where it
/// sits in the stack. Pick ranks layers by this table. The map glue takes
/// each layer's marker kind and types from it, and the map's QML declares
/// the style layers in its order, bottom to top (a GUI test checks the
/// declarations against it), so the layer drawn on top is the one picked
/// first.
namespace mov::view {

/// The catalog station layers, topmost first. A new one is an enumerator
/// here, a case in is_last and a row of catalog_layer_table, each checked
/// by the build.
enum class CatalogLayer : std::uint8_t {
  coops_gauges,
  ndbc,
  usgs,
  coops_predictions,
};

/// Whether `layer` is the last enumerator: the guard that makes a new
/// enumerator break the build here (no default), and then, through the
/// static_assert below the table, until it has its row.
[[nodiscard]] constexpr bool is_last(CatalogLayer layer) noexcept {
  switch (layer) {
    case CatalogLayer::coops_gauges:
    case CatalogLayer::ndbc:
    case CatalogLayer::usgs:
      return false;
    case CatalogLayer::coops_predictions:
      return true;
  }
  return false;
}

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

/// Every layer, topmost first: the table's.
inline constexpr auto every_catalog_layer =
    []<std::size_t... I>(std::index_sequence<I...> /*rows*/) {
      return std::array{catalog_layer_table[I].layer...};
    }(std::make_index_sequence<catalog_layer_table.size()>{});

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

/// The rank every layer of high-water marks shares: above the catalogs, as all
/// project data are, and under the project stations, since a ring about a mark
/// leaves it to be seen and a disc over a ring would hide it. Where the rings
/// are filled, over imagery, the map draws the fill under the marks.
inline constexpr std::size_t hwm_layer_rank = project_layer_rank + 1;

/// Where a layer sits in the stack, counted from the top: 0 is drawn above
/// every other layer, and pick tries the lower ranks first. The catalog
/// layers follow the project's, in the table's order.
[[nodiscard]] constexpr std::size_t rank_of(CatalogLayer layer) noexcept {
  return hwm_layer_rank + 1 + static_cast<std::size_t>(layer);
}

namespace detail {

[[nodiscard]] constexpr bool valid_layer_table() noexcept {
  // Each row's source is a network, and its types are that network's.
  const bool sources =
      std::ranges::all_of(catalog_layer_table, [](const CatalogLayerInfo& row) {
        return network_index(row.source).has_value() and
               std::ranges::all_of(core::app_station_types,
                                   [&row](core::StationType t) {
                                     return not row.types.contains(t) or
                                            core::source_of(t) == row.source;
                                   });
      });
  // Each type in exactly one row.
  const bool partition =
      std::ranges::all_of(core::app_station_types, [](core::StationType type) {
        return std::ranges::count_if(catalog_layer_table,
                                     [type](const CatalogLayerInfo& row) {
                                       return row.types.contains(type);
                                     }) == 1;
      });
  return core::indexed_by_enumerator(catalog_layer_table,
                                     &CatalogLayerInfo::layer) and
         is_last(every_catalog_layer.back()) and sources and partition and
         std::ranges::none_of(catalog_layer_table,
                              [](const CatalogLayerInfo& row) {
                                return row.marker == MarkerKind::project;
                              });
}
static_assert(valid_layer_table(),
              "catalog_layer_table has a row per CatalogLayer, in order, each "
              "of a network's types, and every type in one row");

/// The network of a layer's source, checked by valid_layer_table: a
/// constant-evaluation failure (throw) if it were none.
[[nodiscard]] consteval Network network_of_source(core::DataSource source) {
  const std::optional<Network> network = network_index(source);
  if (not network) {
    throw std::logic_error{
        "a catalog layer's source has no row in network_table"};
  }
  return *network;
}

inline constexpr auto layer_networks =
    []<std::size_t... I>(std::index_sequence<I...> /*rows*/) {
      return std::array{network_of_source(catalog_layer_table[I].source)...};
    }(std::make_index_sequence<catalog_layer_table.size()>{});

}  // namespace detail

/// The network whose catalog's source `layer` draws, and whose payload pick
/// reads for it.
[[nodiscard]] constexpr Network layer_network(CatalogLayer layer) noexcept {
  return detail::layer_networks[static_cast<std::size_t>(layer)];
}

}  // namespace mov::view
