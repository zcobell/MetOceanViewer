// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cassert>
#include <cstddef>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/point_index.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

class ProjectPayload;

/// The payload of a project layer's stations: one feature per location,
/// in order, so station i is ProjectStationRef{layer, i}. Throws
/// std::length_error past core::PointIndex::max_size stations.
[[nodiscard]] ProjectPayload build_project_payload(
    LayerId layer, std::span<const core::Location> stations);

/// What the map and the pointer need of one project layer
/// (docs/gui-design.md section 5.2): its GeoJSON source, its spatial index
/// and each station's identity. Project stations have no station type: a
/// project layer is shown or hidden whole. The minimal form pick needs;
/// G13 adds what the project markers and labels draw (a property per
/// feature, such as its name).
///
/// Invariant: feature i of geojson(), point i of index() and refs()[i] are
/// the same station, for every i below size(). Only build_project_payload
/// makes one.
class ProjectPayload {
 public:
  /// A GeoJSON FeatureCollection, one Point feature per station, with no
  /// properties.
  [[nodiscard]] const std::string& geojson() const& noexcept {
    return geojson_;
  }
  const std::string& geojson() const&& = delete;
  [[nodiscard]] const core::PointIndex& index() const& noexcept {
    return index_;
  }
  const core::PointIndex& index() const&& = delete;
  [[nodiscard]] std::span<const ProjectStationRef> refs() const& noexcept {
    return refs_;
  }
  std::span<const ProjectStationRef> refs() const&& = delete;
  [[nodiscard]] std::size_t size() const noexcept { return refs_.size(); }

  friend bool operator==(const ProjectPayload&,
                         const ProjectPayload&) = default;

 private:
  friend ProjectPayload build_project_payload(
      LayerId layer, std::span<const core::Location> stations);

  ProjectPayload(std::string geojson, core::PointIndex index,
                 std::vector<ProjectStationRef> refs)
      : geojson_{std::move(geojson)},
        index_{std::move(index)},
        refs_{std::move(refs)} {
    assert(index_.size() == refs_.size());
  }

  std::string geojson_;
  core::PointIndex index_;
  std::vector<ProjectStationRef> refs_;
};

}  // namespace mov::view
