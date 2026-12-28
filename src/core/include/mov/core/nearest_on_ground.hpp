// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <concepts>
#include <cstdint>
#include <functional>
#include <optional>
#include <type_traits>
#include <utility>

#include "mov/core/geo.hpp"
#include "mov/core/great_circle.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/units.hpp"

// The nearest point by distance on the ground, for pairing a model's station
// with a gauge (docs/phase6-design.md section 3.4). PointIndex searches the
// Mercator plane, whose scale changes with latitude and which ends at 85
// degrees; core::distance decides here.

namespace mov::core {

/// A box on the Mercator plane that holds every point at most `radius` from
/// `center` on the ground, and more: it is 1 % and a meter wider, for
/// rounding. A circle that reaches a pole spans the world. nullopt when
/// `radius` is negative or NaN; an infinite one is the whole world.
[[nodiscard]] std::optional<MercatorBox> ground_box(Location center,
                                                    Length radius) noexcept;

/// A point found by its distance on the ground.
struct GroundNeighbor {
  std::uint32_t index;
  Length distance;
  friend constexpr bool operator==(const GroundNeighbor&,
                                   const GroundNeighbor&) = default;
};

/// The point of `index` nearest to `center` by core::distance, at most
/// `radius` away (inclusive), of those that `accept(i)` takes; nullopt when
/// there is none. Of equally near points the lowest index wins.
///
/// `locate(i)` is the exact position of point i, the one the index was built
/// from (a precondition): the index keeps only the plane's coordinates, which
/// are clamped near the poles. Both functions are asked only about points in
/// ground_box(center, radius), `accept` only of one that would win. O(sqrt(n)
/// + k) for k points in the box.
template <class Locate, class Accept>
  requires std::same_as<std::remove_cvref_t<
                            std::invoke_result_t<Locate&, std::uint32_t>>,
                        Location> and
           std::predicate<Accept&, std::uint32_t>
[[nodiscard]] std::optional<GroundNeighbor> nearest_on_ground(
    const PointIndex& index, Location center, Length radius, Locate locate,
    Accept accept) {
  const std::optional<MercatorBox> box = ground_box(center, radius);
  if (not box) {
    return std::nullopt;
  }
  std::optional<GroundNeighbor> best;
  const auto wins = [&](const GroundNeighbor& found) {
    return not best or found.distance < best->distance or
           (found.distance == best->distance and found.index < best->index);
  };
  index.for_each_in(*box, [&](std::uint32_t i) {
    const GroundNeighbor found{
        .index = i, .distance = distance(center, std::invoke(locate, i))};
    if (found.distance <= radius and wins(found) and std::invoke(accept, i)) {
      best = found;
    }
  });
  return best;
}

/// The nearest of all points.
template <class Locate>
[[nodiscard]] std::optional<GroundNeighbor> nearest_on_ground(
    const PointIndex& index, Location center, Length radius, Locate locate) {
  return nearest_on_ground(index, center, radius, std::move(locate),
                           [](std::uint32_t) noexcept { return true; });
}

}  // namespace mov::core
