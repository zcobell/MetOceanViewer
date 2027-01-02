// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <compare>
#include <cstdint>
#include <variant>

#include "mov/core/provider/networks.hpp"
#include "mov/core/station.hpp"
#include "mov/core/type_list.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/layer_id.hpp"

namespace mov::view {

/// A station of provider P's catalog, named by its id (docs/gui-design.md
/// section 4.2). Not an index into the catalog: a refresh may replace the
/// catalog, and the id still names the same station afterwards (or none,
/// when the station left the catalog).
template <core::Provider P>
struct CatalogRef {
  core::StationId<P> id;
  friend constexpr auto operator<=>(const CatalogRef&,
                                    const CatalogRef&) = default;
};

/// A station of a project layer (a file the user added): the layer's id and
/// the station's position in that layer. A layer's stations never change
/// after it is read, so the position stays valid for the layer's lifetime.
struct ProjectStationRef {
  LayerId layer;
  std::uint32_t station;
  friend constexpr auto operator<=>(const ProjectStationRef&,
                                    const ProjectStationRef&) = default;
};

/// The identity of anything selectable on the map (docs/gui-design.md
/// sections 1.3 and 4.2): a station of a catalog provider (a CatalogRef
/// per core::AppNetworks entry, in its order), or a project station.
/// Not default-constructible (no station is selected by default: Selection
/// holds an optional). Ordered, so a set or map key: first by alternative
/// (the catalog providers, then project), then by value.
using StationRef = core::apply_types<
    core::append_types<core::map_types<core::AppNetworks, CatalogRef>,
                       ProjectStationRef>,
    std::variant>;

}  // namespace mov::view
