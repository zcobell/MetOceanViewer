// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <optional>
#include <vector>

#include "mov/app/station_facts.hpp"
#include "mov/core/geo.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/pick.hpp"

namespace mov::app {

class MapCamera;

/// What the map draws now, for view::pick and view::markers_here: the
/// installed catalogs' layers with the shown types, and the shown project
/// layers. They refer to `sources`' payloads: for one call, not to keep.
[[nodiscard]] std::vector<view::PickLayer> drawn_layers(StationSources sources);

/// Where `what` is; none for a station or a mark that `sources` do not hold.
[[nodiscard]] std::optional<core::Location> place_of(
    StationSources sources, const view::Selected& what);

/// The stations and marks on the marker of `what` in `camera`'s current view,
/// itself among them (view::markers_here). None before the first view, and for
/// what `sources` do not hold.
[[nodiscard]] std::vector<view::MarkerHere> markers_here(
    const MapCamera& camera, StationSources sources,
    const view::Selected& what);

}  // namespace mov::app
