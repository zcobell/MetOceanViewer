// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/pick.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/filter_map.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/point_index.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/view_scale.hpp"

namespace mov::view {

namespace {

/// A layer's nearest drawn station within reach of the pointer.
struct Candidate {
  std::size_t rank;
  /// The layer's position in pick's span.
  std::size_t position;
  core::MercatorDistance distance;
  /// Whether the pointer is inside the station's drawn disc.
  bool hit;
  /// The station's position in its layer's payload; only the winner's
  /// StationRef is built.
  std::uint32_t index;
};

/// The StationRef of the station at `index` in `layer`'s payload.
[[nodiscard]] StationRef ref_at(const PickLayer& layer, std::uint32_t index) {
  return std::visit(
      core::Overloaded{[index](const CatalogPickLayer& l) {
                         return l.payload.stations()[index].ref;
                       },
                       [index](const ProjectPickLayer& l) {
                         return StationRef{l.payload.refs()[index]};
                       }},
      layer);
}

/// What pick asks of every layer: the pointer, the scale's zoom, and the
/// tolerance as a distance.
struct Probe {
  core::MercatorPoint pointer;
  ViewScale scale;
  StyleZoom zoom;
  core::MercatorDistance tolerance;

  /// The nearest station `accept` takes within the larger of the marker's
  /// radius and the tolerance: one search answers both of pick's steps.
  template <class Accept>
  [[nodiscard]] std::optional<Candidate> nearest(const core::PointIndex& index,
                                                 MarkerKind marker,
                                                 std::size_t rank,
                                                 std::size_t position,
                                                 Accept accept) const {
    const core::MercatorDistance radius =
        scale.distance_of(marker_radius(marker, zoom));
    return index
        .nearest_in_mercator(pointer, std::max(radius, tolerance), accept)
        .transform([&](const core::Neighbor& n) {
          return Candidate{.rank = rank,
                           .position = position,
                           .distance = n.distance,
                           .hit = n.distance <= radius,
                           .index = n.index};
        });
  }

  [[nodiscard]] std::optional<Candidate> candidate(const PickLayer& layer,
                                                   std::size_t position) const {
    return std::visit(
        core::Overloaded{
            [&](const CatalogPickLayer& l) -> std::optional<Candidate> {
              const CatalogLayerInfo& row = info(l.layer);
              const core::TypeSet drawn = l.shown & row.types;
              if (drawn.empty()) {
                return std::nullopt;
              }
              const std::span<const PayloadStation> stations =
                  l.payload.stations();
              return nearest(l.payload.index(), row.marker, rank_of(l.layer),
                             position, [stations, drawn](std::uint32_t i) {
                               return not(stations[i].types & drawn).empty();
                             });
            },
            [&](const ProjectPickLayer& l) -> std::optional<Candidate> {
              return nearest(l.payload.index(), MarkerKind::project,
                             project_layer_rank, position,
                             [](std::uint32_t) { return true; });
            }},
        layer);
  }
};

}  // namespace

std::optional<StationRef> pick(std::span<const PickLayer> layers,
                               core::MercatorPoint pointer, ViewScale scale,
                               Pixels tolerance) {
  const Probe probe{.pointer = pointer,
                    .scale = scale,
                    .zoom = scale.zoom(),
                    .tolerance = scale.distance_of(tolerance)};
  // One search per layer, then the layers in stacking order: by (rank,
  // position), unique per layer.
  std::vector<Candidate> found = core::filter_map(
      std::views::iota(std::size_t{0}, layers.size()),
      [&](std::size_t i) { return probe.candidate(layers[i], i); });
  std::ranges::sort(found, {}, [](const Candidate& c) {
    return std::pair{c.rank, c.position};
  });
  // 1. The first layer with a hit: key (rank, position). Within the layer,
  // nearest_in_mercator chose by (distance, position in the payload).
  if (const auto hit = std::ranges::find_if(found, &Candidate::hit);
      hit != found.end()) {
    return ref_at(layers[hit->position], hit->index);
  }
  // 2. The nearest center within the tolerance: key (distance, rank,
  // position). min_element keeps the first of equals, and `found` is in
  // (rank, position) order.
  auto within = found | std::views::filter([&probe](const Candidate& c) {
                  return c.distance <= probe.tolerance;
                });
  const auto nearest =
      std::ranges::min_element(within, {}, &Candidate::distance);
  if (nearest == within.end()) {
    return std::nullopt;
  }
  return ref_at(layers[nearest->position], nearest->index);
}

}  // namespace mov::view
