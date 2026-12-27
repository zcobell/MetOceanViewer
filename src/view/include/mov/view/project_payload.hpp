// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cassert>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/point_index.hpp"
#include "mov/io/geojson.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

class ProjectPayload;

/// The feature property that marks a station of `layer`, `layer_<id>`
/// (`layer_7`), always true. The map's project style layer colors and
/// filters every project station by it (`["has", "layer_7"]`), so showing,
/// hiding or recoloring a layer changes an expression, never the source.
[[nodiscard]] io::PropertyName project_property(LayerId layer);

/// The keys of a project layer's entry in the map's list of layers (the
/// app's ProjectLayerListModel::mapLayers), spelled once: the app writes
/// them and the map's style (ui's StationStyle) reads them.
namespace project_map_layer {
/// The layer's feature property ("layer_7", project_property).
inline constexpr std::string_view property = "property";
/// Its palette slot, an index into Tokens.projectPalette.
inline constexpr std::string_view slot = "slot";
/// Whether it is shown.
inline constexpr std::string_view shown = "shown";
}  // namespace project_map_layer

/// The payload of a project layer's stations: one feature per location,
/// in order, so station i is ProjectStationRef{layer, i}, each with its
/// layer's project_property. Throws std::length_error past
/// core::PointIndex::max_size stations.
[[nodiscard]] ProjectPayload build_project_payload(
    LayerId layer, std::span<const core::Location> stations);

/// The map's one project source (docs/gui-design.md section 5.2): every
/// feature of `layers`, in their order, as one FeatureCollection. Each
/// layer's features keep their project_property, so the style tells the
/// layers apart. It copies the layers' features, written once each by
/// build_project_payload (io::join_feature_lists): linear in their size.
/// The pointers must not be null.
[[nodiscard]] std::string project_source(
    std::span<const ProjectPayload* const> layers);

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

  friend bool operator==(const ProjectPayload&,
                         const ProjectPayload&) = default;

 private:
  friend ProjectPayload build_project_payload(
      LayerId layer, std::span<const core::Location> stations);

  ProjectPayload(std::string features, core::PointIndex index,
                 std::vector<ProjectStationRef> refs)
      : features_{std::move(features)},
        index_{std::move(index)},
        refs_{std::move(refs)} {
    assert(index_.size() == refs_.size());
  }

  std::string features_;
  core::PointIndex index_;
  std::vector<ProjectStationRef> refs_;
};

}  // namespace mov::view
