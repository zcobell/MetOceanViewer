// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>

#include "mov/core/mercator.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/station_payload.hpp"

namespace mov::view {

/// One style layer as pick sees it: the payload its source holds, the
/// types it shows (its filter) and how it draws them. One payload can back
/// several layers: the CO-OPS source feeds both the gauge layer and the
/// prediction layer, each with its own types and marker.
struct PickLayer {
  std::reference_wrapper<const StationPayload> payload;
  /// A feature is in the layer when its types intersect these; a layer
  /// with none shows nothing (its visibility is `none`).
  core::TypeSet enabled;
  MarkerKind kind;
};

/// What pick found: the layer (its position in pick's span) and the
/// feature (its position in that layer's payload). The payload's refs()
/// name the station.
struct Pick {
  std::size_t layer;
  std::uint32_t feature;
  friend constexpr bool operator==(const Pick&, const Pick&) = default;
};

/// The pick tolerance: a click this near a marker's center selects it
/// when it hits no marker.
inline constexpr Pixels pick_tolerance = *Pixels::make(8.0);

/// The feature under `pointer` (docs/gui-design.md section 5.3, S6), over
/// `layers` listed topmost first, in a view of `scale`:
/// 1. A hit is a feature whose drawn disc (marker_radius of its layer's
///    kind at scale.zoom()) holds the pointer. The topmost layer with a hit
///    wins, and in it the nearest center.
/// 2. With no hit, the nearest center within `tolerance` wins, whatever its
///    layer; of equally near centers, the one in the higher layer.
/// Within a layer, of equally near centers, the lower feature wins. Only a
/// feature whose types intersect its layer's `enabled` is considered.
/// nullopt when nothing qualifies. Distances are on the Mercator plane, the
/// shorter way round across the antimeridian, as the map draws markers.
[[nodiscard]] std::optional<Pick> pick(std::span<const PickLayer> layers,
                                       core::MercatorPoint pointer,
                                       ViewScale scale, Pixels tolerance);

}  // namespace mov::view
