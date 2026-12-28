// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <vector>

#include "mov/app/station_facts.hpp"
#include "mov/view/pick.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

class MapCamera;

/// What the map draws now, for view::pick and view::stations_here: the
/// installed catalogs' layers with the shown types, and the shown project
/// layers. They refer to `sources`' payloads: for one call, not to keep.
[[nodiscard]] std::vector<view::PickLayer> drawn_layers(StationSources sources);

/// The stations on `station`'s marker in `camera`'s current view, itself among
/// them (view::stations_here). None before the first view, and for a station
/// that `sources` do not hold.
[[nodiscard]] std::vector<view::StationHere> stations_here(
    const MapCamera& camera, StationSources sources,
    const view::StationRef& station);

}  // namespace mov::app
