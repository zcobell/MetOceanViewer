// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/point_index.hpp"
#include "mov/io/geojson.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/ring_step.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

class ProjectPayload;

/// The feature property that marks a station of `layer`, `layer_<id>`
/// (`layer_7`), always true. The map's project style layer colors and
/// filters every project station by it (`["has", "layer_7"]`), so recoloring
/// a layer changes an expression, never the source.
[[nodiscard]] io::PropertyName project_property(LayerId layer);

/// The keys of a project layer's entry in the map's list of layers (the
/// app's ProjectLayerListModel::mapLayers), spelled once: the app writes
/// them and the map's style (ui's StationStyle) reads them.
namespace project_map_layer {
/// The layer's feature property ("layer_7", project_property).
inline constexpr std::string_view property = "property";
/// Its color (app::LayerColor).
inline constexpr std::string_view color = "color";
/// Whether it is shown.
inline constexpr std::string_view shown = "shown";
}  // namespace project_map_layer

/// The features' properties that tell a ring's step (RingPlace), true where
/// they are: none for the first, so that a ring that stands alone has only its
/// layer's.
namespace project_feature {
/// The ring of RingStep `step` has; empty for the first step.
[[nodiscard]] constexpr std::string_view ring(RingStep step) noexcept {
  constexpr std::array<std::string_view, RingStep::count> names{"", "ring_2",
                                                                "ring_3"};
  return names[step.index()];
}
/// A station whose ring is not drawn.
inline constexpr std::string_view undrawn = "undrawn";
/// Of a mark (MapMarks) about a project station, not of the source: the index
/// of the widest ring drawn there (RingPlace::widest), around which the mark's
/// rings go; absent for the first.
inline constexpr std::string_view widest = "widest_ring";
}  // namespace project_feature

/// Where a station is, to about a meter: cells of 1e-5 degrees, of the
/// coordinates as floats, so a coordinate has one key as a double and as the
/// float a file made of it. Equal keys are one position; two stations a hair
/// apart can still fall into two cells. See same_place.hpp for the other
/// rules of "the same place".
enum class PositionKey : std::uint64_t {};
[[nodiscard]] PositionKey position_key(core::Location at) noexcept;

/// The payload of a project layer's stations: one feature per location,
/// in order, so station i is ProjectStationRef{layer, i}, each with its
/// layer's project_property. Throws std::length_error past
/// core::PointIndex::max_size stations.
[[nodiscard]] ProjectPayload build_project_payload(
    LayerId layer, std::span<const core::Location> stations);

/// A layer of project_source, and its stations' rings (nest_rings), which are
/// empty while each stands alone and for a layer that is not shown.
struct SourceLayer {
  /// Not null.
  const ProjectPayload* payload;
  std::span<const RingPlace> rings{};
};

/// The map's one project source (docs/gui-design.md section 5.2): every
/// feature of `layers`, in their order, as one FeatureCollection. Each
/// layer's features keep their project_property, so the style tells the
/// layers apart. A layer without rings has its features as
/// build_project_payload wrote them, copied; those of a nested one are written
/// here, with project_feature's properties. Linear in the stations.
[[nodiscard]] std::string project_source(std::span<const SourceLayer> layers);

/// What the map and the pointer need of one project layer
/// (docs/gui-design.md section 5.2): its GeoJSON features, its spatial
/// index and
/// each station's identity. Project stations have no station type: a
/// project layer is shown or hidden whole. The station labels come from
/// the app (MapMarks), not from the source, so a feature carries only its
/// layer's property.
///
/// Invariant: feature i of features(), point i of index() and refs()[i] are
/// the same station, for every i below size(). Only build_project_payload
/// makes one.
class ProjectPayload {
 public:
  /// The stations as a GeoJSON feature list (io::format_point_feature_list:
  /// the features of a collection, without it), one Point feature per
  /// station, each with the one property project_property(layer): true.
  /// Empty for no station.
  [[nodiscard]] const std::string& features() const& noexcept {
    return features_;
  }
  [[nodiscard]] const std::string& features() const&& = delete;
  [[nodiscard]] const core::PointIndex& index() const& noexcept {
    return index_;
  }
  [[nodiscard]] const core::PointIndex& index() const&& = delete;
  [[nodiscard]] std::span<const ProjectStationRef> refs() const& noexcept {
    return refs_;
  }
  [[nodiscard]] std::span<const ProjectStationRef> refs() const&& = delete;
  [[nodiscard]] std::size_t size() const noexcept { return refs_.size(); }
  /// Where each station is, as nest_rings compares it.
  [[nodiscard]] std::span<const PositionKey> position_keys() const& noexcept {
    return position_keys_;
  }
  [[nodiscard]] std::span<const PositionKey> position_keys() const&& = delete;
  /// features(), with the property of each station's ring. `rings` is empty or
  /// has one for each station.
  [[nodiscard]] std::string features_with(
      std::span<const RingPlace> rings) const;

  friend bool operator==(const ProjectPayload&,
                         const ProjectPayload&) = default;

 private:
  friend ProjectPayload build_project_payload(
      LayerId layer, std::span<const core::Location> stations);

  ProjectPayload(LayerId layer, std::span<const core::Location> stations,
                 core::PointIndex index, std::vector<ProjectStationRef> refs);

  LayerId layer_;
  std::vector<core::Location> locations_;
  std::vector<PositionKey> position_keys_;
  std::string features_;
  core::PointIndex index_;
  std::vector<ProjectStationRef> refs_;
};

}  // namespace mov::view
