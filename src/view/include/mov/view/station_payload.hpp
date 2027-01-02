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

#include "mov/core/point_index.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

/// The property a USGS site that is not current carries, as `false`.
inline constexpr std::string_view active_property = "active";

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

/// What the pointer and the counts need of one provider's stations, kept
/// as long as the layer (docs/gui-design.md section 5.2): the spatial index
/// pick searches, and each station's identity and types.
///
/// Invariant: point i of index() and stations()[i] are the same station,
/// for every i below size(), and feature i of the GeoJSON built with it
/// (BuiltPayload). Only build_station_payload makes a payload, so no other
/// one exists. Built on a worker and shared read-only.
class StationPayload {
 public:
  [[nodiscard]] const core::PointIndex& index() const& noexcept {
    return index_;
  }
  [[nodiscard]] const core::PointIndex& index() const&& = delete;
  [[nodiscard]] std::span<const PayloadStation> stations() const& noexcept {
    return stations_;
  }
  [[nodiscard]] std::span<const PayloadStation> stations() const&& = delete;
  [[nodiscard]] std::size_t size() const noexcept { return stations_.size(); }

  friend bool operator==(const StationPayload&,
                         const StationPayload&) = default;

 private:
  friend struct detail::PayloadBuilder;

  StationPayload(core::PointIndex index, std::vector<PayloadStation> stations)
      : index_{std::move(index)}, stations_{std::move(stations)} {
    assert(index_.size() == stations_.size());
  }

  core::PointIndex index_;
  std::vector<PayloadStation> stations_;
};

/// A catalog's map source and payload, built together: the GeoJSON is
/// consumed once (the app converts it for the map and drops it), the
/// payload is kept with the layer. Feature i of `geojson` is payload's
/// station i.
struct BuiltPayload {
  /// A GeoJSON FeatureCollection, one Point feature per station, each with
  /// a `true` property per type it has (named by the type's token) and, for
  /// a USGS site that is not current (core::usgs_site_current),
  /// `"active":false`.
  std::string geojson;
  StationPayload payload;
  friend bool operator==(const BuiltPayload&, const BuiltPayload&) = default;
};

/// The source and payload of a catalog: its stations that have a type
/// (core::station_types), in catalog order (by id). Runs on a worker: for
/// the 16,902-site USGS catalog it formats about 2 MB of GeoJSON.
/// Defined for every core::AppNetworks entry.
template <io::CatalogProvider P>
[[nodiscard]] BuiltPayload build_station_payload(const io::Catalog<P>& catalog);

}  // namespace mov::view
