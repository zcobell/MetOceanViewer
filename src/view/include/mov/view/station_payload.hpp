// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cassert>
#include <cstddef>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "mov/core/point_index.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

namespace detail {
struct PayloadBuilder;
}  // namespace detail

/// One station of a payload: who it is and its types (never empty: a
/// station without a type is never drawn, so it is not in a payload).
struct PayloadStation {
  StationRef ref;
  core::TypeSet types;
  friend bool operator==(const PayloadStation&,
                         const PayloadStation&) = default;
};

/// What the map and the pointer need of one provider's stations
/// (docs/gui-design.md section 5.2): the GeoJSON source, the spatial index
/// pick searches, and each station's identity and types.
///
/// Invariant: feature i of geojson(), point i of index() and stations()[i]
/// are the same station, for every i below size(). Only
/// build_station_payload makes a payload, so no other one exists. Built on
/// a worker and shared read-only (shared_ptr<const StationPayload>).
class StationPayload {
 public:
  /// A GeoJSON FeatureCollection, one Point feature per station, each with
  /// a `true` property per type it has (named by the type's token) and, for
  /// a USGS site that is not current (core::usgs_site_current),
  /// `"active":false`.
  [[nodiscard]] const std::string& geojson() const& noexcept {
    return geojson_;
  }
  const std::string& geojson() const&& = delete;
  [[nodiscard]] const core::PointIndex& index() const& noexcept {
    return index_;
  }
  const core::PointIndex& index() const&& = delete;
  [[nodiscard]] std::span<const PayloadStation> stations() const& noexcept {
    return stations_;
  }
  std::span<const PayloadStation> stations() const&& = delete;
  [[nodiscard]] std::size_t size() const noexcept { return stations_.size(); }

  friend bool operator==(const StationPayload&,
                         const StationPayload&) = default;

 private:
  friend struct detail::PayloadBuilder;

  StationPayload(std::string geojson, core::PointIndex index,
                 std::vector<PayloadStation> stations)
      : geojson_{std::move(geojson)},
        index_{std::move(index)},
        stations_{std::move(stations)} {
    assert(index_.size() == stations_.size());
  }

  std::string geojson_;
  core::PointIndex index_;
  std::vector<PayloadStation> stations_;
};

/// The payload of a catalog: its stations that have a type
/// (core::station_types), in catalog order (by id). Runs on a worker: for
/// the 16,902-site USGS catalog it formats about 2 MB of GeoJSON.
[[nodiscard]] StationPayload build_station_payload(
    const io::Catalog<core::provider::Coops>& catalog);
[[nodiscard]] StationPayload build_station_payload(
    const io::Catalog<core::provider::Usgs>& catalog);
[[nodiscard]] StationPayload build_station_payload(
    const io::Catalog<core::provider::Ndbc>& catalog);

}  // namespace mov::view
