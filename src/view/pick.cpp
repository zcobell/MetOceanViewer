// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/pick.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/filter_map.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/ring_step.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/station_payload.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/view_scale.hpp"

namespace mov::view {

namespace {

/// One category of each size a mark is drawn in: the classes from the middle
/// up, whose sizes those below it mirror.
constexpr std::array hwm_sizes{core::HwmCategory::bin4, core::HwmCategory::bin5,
                               core::HwmCategory::bin6,
                               core::HwmCategory::bin7};
// A category of a size that is not among them could not be picked.
static_assert(std::ranges::all_of(core::every_hwm_category,
                                  [](core::HwmCategory category) {
                                    return std::ranges::contains(
                                        hwm_sizes, steps_from_middle(category),
                                        steps_from_middle);
                                  }));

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

/// The ref of what is at `index` in `layer`'s payload.
[[nodiscard]] Selected ref_at(const PickLayer& layer, std::uint32_t index) {
  return std::visit(
      core::Overloaded{[index](const CatalogPickLayer& l) {
                         return Selected{l.payload.stations()[index].ref};
                       },
                       [index](const ProjectPickLayer& l) {
                         return Selected{StationRef{l.payload.refs()[index]}};
                       },
                       [index](const HwmPickLayer& l) {
                         return Selected{
                             HwmRef{.layer = l.payload.layer(), .mark = index}};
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

  /// The nearest station `accept` takes within the larger of the radius they
  /// are `drawn` with and the tolerance: one search answers both of pick's
  /// steps.
  template <class Accept>
  [[nodiscard]] std::optional<Candidate> nearest(const core::PointIndex& index,
                                                 Pixels drawn, std::size_t rank,
                                                 std::size_t position,
                                                 Accept accept) const {
    const core::MercatorDistance radius = scale.distance_of(drawn);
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
              return nearest(l.payload.index(), marker_radius(row.marker, zoom),
                             rank_of(l.layer), position,
                             [stations, drawn](std::uint32_t i) {
                               return not(stations[i].types & drawn).empty();
                             });
            },
            [&](const ProjectPickLayer& l) {
              return candidate_of_rings(l, position);
            },
            [&](const HwmPickLayer& l) {
              return candidate_of_marks(l, position);
            }},
        layer);
  }

  /// A search for each ring step the layer's stations may have, since each has
  /// its own radius: a hit before a near miss, then the nearest.
  [[nodiscard]] std::optional<Candidate> candidate_of_rings(
      const ProjectPickLayer& layer, std::size_t position) const {
    const std::span<const RingStep> steps = std::span{RingStep::all}.first(
        layer.rings.empty() ? 1 : RingStep::count);
    const std::vector<Candidate> found =
        core::filter_map(steps, [&](RingStep step) {
          return nearest(layer.payload.index(), project_radius(zoom, step),
                         project_layer_rank, position,
                         [rings = layer.rings, step](std::uint32_t i) {
                           return ring_of(rings, i).step == step;
                         });
        });
    return best_of(found);
  }

  /// The same by the size of a mark: a search for each of them.
  [[nodiscard]] std::optional<Candidate> candidate_of_marks(
      const HwmPickLayer& layer, std::size_t position) const {
    const std::span<const core::HwmCategory> categories =
        layer.payload.categories();
    assert(layer.index.size() == categories.size());
    return best_of(core::filter_map(hwm_sizes, [&](core::HwmCategory size) {
      return nearest(
          layer.index, hwm_radius(size, zoom), hwm_layer_rank, position,
          [categories, steps = steps_from_middle(size)](std::uint32_t i) {
            return steps_from_middle(categories[i]) == steps;
          });
    }));
  }

  /// A hit before a near miss, then the nearest, then the first.
  [[nodiscard]] static std::optional<Candidate> best_of(
      std::span<const Candidate> found) {
    const auto best =
        std::ranges::min_element(found, {}, [](const Candidate& c) {
          return std::tuple{not c.hit, c.distance, c.index};
        });
    return best == found.end() ? std::nullopt : std::optional{*best};
  }
};

/// A layer of stations: its marker, rank, index, and which of them it draws.
struct DrawnLayer {
  MarkerKind marker;
  std::size_t rank;
  const core::PointIndex* index;
  /// The catalog's stations; empty for a project layer, which has rings.
  std::span<const PayloadStation> stations;
  core::TypeSet drawn;
  /// A project layer's; empty for a catalog's.
  std::span<const ProjectStationRef> refs;
  std::span<const RingPlace> rings;

  /// nullopt for a layer of marks, which has no stations.
  [[nodiscard]] static std::optional<DrawnLayer> of(const PickLayer& layer) {
    return std::visit(
        core::Overloaded{
            [](const CatalogPickLayer& l) {
              const CatalogLayerInfo& row = info(l.layer);
              return std::optional{DrawnLayer{.marker = row.marker,
                                              .rank = rank_of(l.layer),
                                              .index = &l.payload.index(),
                                              .stations = l.payload.stations(),
                                              .drawn = l.shown & row.types,
                                              .refs = {},
                                              .rings = {}}};
            },
            [](const ProjectPickLayer& l) {
              return std::optional{DrawnLayer{.marker = MarkerKind::project,
                                              .rank = project_layer_rank,
                                              .index = &l.payload.index(),
                                              .stations = {},
                                              .drawn = {},
                                              .refs = l.payload.refs(),
                                              .rings = l.rings}};
            },
            [](const HwmPickLayer&) { return std::optional<DrawnLayer>{}; }},
        layer);
  }
  /// Whether station `i` is one of those the map shows here. A project
  /// station always is, also where the rings of later layers cover its own: a
  /// click must lead to it.
  [[nodiscard]] bool shows(std::uint32_t i) const {
    return stations.empty() or not(stations[i].types & drawn).empty();
  }
  [[nodiscard]] StationRef ref(std::uint32_t i) const {
    return stations.empty() ? StationRef{refs[i]} : stations[i].ref;
  }
  /// Of a station without a ring, the first ring's. Precondition: shows(i).
  [[nodiscard]] double radius(std::uint32_t i, StyleZoom zoom) const {
    return marker_radius(marker, zoom).value() +
           ring_widening(ring_of(rings, i).step.value_or(RingStep{})).value();
  }
};

/// A drawn station within the farthest reach of the one asked about.
struct Nearby {
  StationHere station;
  double radius;
  double distance;
};

}  // namespace

std::optional<Selected> pick(std::span<const PickLayer> layers,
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

std::vector<StationHere> stations_here(std::span<const PickLayer> layers,
                                       const StationRef& station,
                                       core::MercatorPoint place,
                                       ViewScale scale) {
  const StyleZoom zoom = scale.zoom();
  const auto radius_of = [zoom](MarkerKind kind) {
    return marker_radius(kind, zoom).value();
  };
  // No two radii differ by more than the largest one.
  const double largest =
      std::ranges::max(every_marker_kind | std::views::transform(radius_of)) +
      ring_widening(RingStep::all.back()).value();
  const core::MercatorDistance reach =
      scale.distance_of(*Pixels::make(here_tolerance.value() + largest));

  std::vector<DrawnLayer> stack = core::filter_map(layers, &DrawnLayer::of);
  std::ranges::stable_sort(stack, {}, &DrawnLayer::rank);
  // A loop: each layer adds the stations its index finds, by a visitor.
  std::vector<Nearby> nearby;
  std::vector<core::Neighbor> found;
  for (std::size_t place_in_stack = 0; place_in_stack < stack.size();
       ++place_in_stack) {
    const DrawnLayer& drawn = stack[place_in_stack];
    found.clear();
    drawn.index->for_each_within(place, reach, [&](core::Neighbor n) {
      if (drawn.shows(n.index)) {
        found.push_back(n);
      }
    });
    std::ranges::sort(found, {}, &core::Neighbor::index);
    std::ranges::transform(
        found, std::back_inserter(nearby), [&](const core::Neighbor& n) {
          return Nearby{
              .station = {.ref = drawn.ref(n.index), .layer = place_in_stack},
              .radius = drawn.radius(n.index, zoom),
              .distance =
                  n.distance.world_widths() / scale.world_widths_per_pixel()};
        });
  }

  const auto itself = std::ranges::find(
      nearby, station,
      [](const Nearby& n) -> const StationRef& { return n.station.ref; });
  const bool is_drawn = itself != nearby.end();
  const double radius =
      is_drawn ? itself->radius : radius_of(MarkerKind::gauge);
  std::vector<StationHere> here = core::filter_map(
      nearby, [&](const Nearby& n) -> std::optional<StationHere> {
        const double limit =
            here_tolerance.value() + std::abs(n.radius - radius);
        return n.station.ref == station or n.distance < limit
                   ? std::optional{n.station}
                   : std::nullopt;
      });
  if (not is_drawn) {
    here.insert(here.begin(), StationHere{.ref = station, .layer = 0});
  }
  return here;
}

}  // namespace mov::view
