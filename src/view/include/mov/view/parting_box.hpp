// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <optional>
#include <span>

#include "mov/core/geo.hpp"
#include "mov/view/project_summary.hpp"
#include "mov/view/view_scale.hpp"

/// Whether zooming in parts stations that lie on each other
/// (docs/gui-design.md section 5.5, decision 154).
namespace mov::view {

/// The style zoom at which the map stops when it zooms in to stations
/// (StationMap.qml's flyToBox; test_station_style.cpp pins the two equal).
inline constexpr StyleZoom closest_flight = *StyleZoom::make(12.0);

/// How far apart, there, the stations must reach for the flight to be worth
/// it: a gauge's marker across, so that two stand beside each other.
inline constexpr Pixels parted = *Pixels::make(22.0);

/// The box of `stations`, for a flight to them. nullopt when at
/// closest_flight its longer side is still shorter than `parted`: they would
/// lie on each other as they do now. nullopt too for a box across the
/// antimeridian, which no flight takes.
[[nodiscard]] std::optional<GeoBounds> parting_box(
    std::span<const core::Location> stations);

}  // namespace mov::view
