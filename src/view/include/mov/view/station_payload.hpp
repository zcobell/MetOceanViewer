// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <cstddef>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "mov/core/point_index.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

namespace detail {
struct PayloadBuilder;
}  // namespace detail

/// What the map and the pointer need of one station layer
/// (docs/gui-design.md section 5.2): the GeoJSON source, the spatial index
/// pick searches, and each station's identity and types.
///
/// Invariant: feature i of geojson(), point i of index(), refs()[i] and
/// types()[i] are the same station, for every i below size(). Only
/// build_station_payload makes a payload, so no other one exists. Built on
/// a worker and shared read-only (shared_ptr<const StationPayload>).
class StationPayload {
 public:
  /// A GeoJSON FeatureCollection, one Point feature per station, each with
  /// a `true` property per type it has (named by the type's token) and, for
  /// a USGS site that is not current (usgs_site_current), `"active":false`.
  [[nodiscard]] const std::string& geojson() const& noexcept {
    return geojson_;
  }
  const std::string& geojson() const&& = delete;
  [[nodiscard]] const core::PointIndex& index() const& noexcept {
    return index_;
  }
  const core::PointIndex& index() const&& = delete;
  [[nodiscard]] std::span<const StationRef> refs() const& noexcept {
    return refs_;
  }
  std::span<const StationRef> refs() const&& = delete;
  /// The types of each station: never empty (a station without a type is
  /// never drawn, so it is not in the payload).
  [[nodiscard]] std::span<const core::TypeSet> types() const& noexcept {
    return types_;
  }
  std::span<const core::TypeSet> types() const&& = delete;
  [[nodiscard]] std::size_t size() const noexcept { return refs_.size(); }

  friend bool operator==(const StationPayload&,
                         const StationPayload&) = default;

 private:
  friend struct detail::PayloadBuilder;

  StationPayload(std::string geojson, core::PointIndex index,
                 std::vector<StationRef> refs, std::vector<core::TypeSet> types)
      : geojson_{std::move(geojson)},
        index_{std::move(index)},
        refs_{std::move(refs)},
        types_{std::move(types)} {}

  std::string geojson_;
  core::PointIndex index_;
  std::vector<StationRef> refs_;
  std::vector<core::TypeSet> types_;
};

/// How long after its last value a USGS series still counts as current,
/// measured back from the day the catalog was generated.
inline constexpr std::chrono::days usgs_current_within{30};

/// Whether a USGS site is current (drawn at full opacity): one of its
/// series is ongoing (no last day) or has a last day at most
/// usgs_current_within before `generated`'s day. A series' last day is the
/// day of its last value (decision 33 includes ended series), so "ongoing"
/// alone would call every site ended a day after the catalog was fetched.
/// A site with no series is not current.
[[nodiscard]] bool usgs_site_current(
    const core::Capabilities<core::provider::Usgs>& caps,
    std::chrono::sys_days generated) noexcept;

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
