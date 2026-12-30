// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include "mov/core/mercator.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/view/mark_payload.hpp"
#include "mov/view/mark_ref.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/ring_step.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/station_payload.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/view_scale.hpp"

/// Which station or mark the pointer is on, and which other stations lie under
/// it (docs/gui-design.md section 5.3, S6 and decision 154).
///
/// The caller (app::MapPointer) builds the PickLayers for each pick from the
/// layers that are visible at that moment, and does not keep them: they
/// refer to payloads that are replaced when a catalog is refreshed or a
/// project layer is added.
namespace mov::view {

/// A catalog style layer as pick sees it: the payload its source holds,
/// the types the user shows, and which layer it is. The layer's row of
/// catalog_layer_table gives its marker, the types it may draw and its
/// rank. A station is in the layer when its types meet both `shown` and
/// the row's types, so `shown` may be the session's whole set. One payload
/// backs several layers: the CO-OPS source feeds the gauge layer and the
/// prediction layer.
struct CatalogPickLayer {
  const StationPayload& payload;
  core::TypeSet shown;
  CatalogLayer layer;
};

/// A visible project layer: every station of its payload is drawn, as a
/// project marker, at project_layer_rank, but those whose ring is not
/// (RingPlace). `rings` is as nest_rings gives it, and as the map draws them.
struct ProjectPickLayer {
  const ProjectPayload& payload;
  std::span<const RingPlace> rings{};
};

/// A visible layer of high-water marks: every mark is drawn, at
/// mark_layer_rank, as large as its category says (mark_radius).
struct MarkPickLayer {
  /// Of the payload's marks, in the file's order as its categories() are, so
  /// of their number.
  const core::PointIndex& index;
  const MarkPayload& payload;
};

using PickLayer =
    std::variant<CatalogPickLayer, ProjectPickLayer, MarkPickLayer>;

/// The pick tolerance, for a click and for hover alike: a pointer this
/// near a marker's center selects it when it hits no marker. Callers pass
/// this. Provisional until it is tried on real hardware
/// (docs/gui-design.md section 9).
inline constexpr Pixels pick_tolerance = *Pixels::make(8.0);

/// What is under `pointer`, in a view of `scale`, over `layers` in any order:
/// pick ranks them by rank_of (project layers at project_layer_rank and layers
/// of marks at mark_layer_rank, in the order given). What is said of stations
/// here holds for marks too. Distances are on the Mercator plane, the shorter
/// way round across the antimeridian, as the map draws markers.
/// 1. A hit is a station whose drawn disc (marker_radius of its layer's
///    marker at scale.zoom(), project_radius of its ring, or mark_radius) holds
///    the pointer, edge included. The first layer by (rank, position in
///    `layers`) with a hit wins, and in it the hit by (distance, position in
///    the payload). Of nested rings the innermost that holds the pointer
///    wins, since its layer is the first of theirs. Of marks at one place the
///    first wins, which the map draws over the others (mark_source).
/// 2. With no hit, the station by (distance, rank, position in `layers`,
///    position in the payload) within `tolerance` of its center wins.
/// nullopt when neither finds one.
[[nodiscard]] std::optional<Selected> pick(std::span<const PickLayer> layers,
                                           core::MercatorPoint pointer,
                                           ViewScale scale, Pixels tolerance);

/// How far apart two markers' centers may be, beside the difference of their
/// radii, for the markers to lie on each other: less than this, and too
/// little of the lower one shows to aim at.
inline constexpr Pixels here_tolerance = *Pixels::make(4.0);

/// A station that is here (stations_here), and where its marker is in the
/// stack.
struct StationHere {
  StationRef ref;
  /// Its layer's place among `layers`, counted from the top: 0 is drawn over
  /// every other.
  std::size_t layer;
  friend bool operator==(const StationHere&, const StationHere&) = default;
};

/// The stations whose markers lie on `station`'s, itself among them, in a view
/// of `scale`: each shown station S with
///
///     distance(station, S) < here_tolerance + |radius(station) - radius(S)|
///
/// between centers, the radii those the map draws at scale.zoom(). A project
/// station whose ring later layers cover (RingPlace::step) is shown too, with
/// the first ring's radius: the list is where a click finds it. So "here"
/// is mutual, but does not chain: A and C may each lie on B and not on each
/// other. By layer from the top, then by position in the payload; the layers
/// rank as in pick.
///
/// High-water marks are no stations: they are not in the list, and their layers
/// do not count in StationHere::layer.
///
/// `place` is where `station` is. A `station` that no layer draws (its type
/// is hidden) leads the list, and counts as a gauge.
[[nodiscard]] std::vector<StationHere> stations_here(
    std::span<const PickLayer> layers, const StationRef& station,
    core::MercatorPoint place, ViewScale scale);

}  // namespace mov::view
