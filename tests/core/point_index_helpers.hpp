// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Brute-force baselines for PointIndex and a reproducible point generator,
// shared by the constexpr tests, the property tests and the benchmarks.
// Everything is constexpr so STATIC_REQUIRE can use it.

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "mov/core/detail/numeric.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/to_vector.hpp"

namespace mov::test {

/// SplitMix64: fully specified, so a seed gives the same points with every
/// standard library (std::uniform_real_distribution does not).
class SplitMix {
 public:
  explicit constexpr SplitMix(std::uint64_t seed) noexcept : state_{seed} {}

  constexpr std::uint64_t next() noexcept {
    state_ += 0x9E37'79B9'7F4A'7C15U;
    std::uint64_t z = state_;
    z = (z ^ (z >> 30U)) * 0xBF58'476D'1CE4'E5B9U;
    z = (z ^ (z >> 27U)) * 0x94D0'49BB'1331'11EBU;
    return z ^ (z >> 31U);
  }

  /// Uniform in [0, 1), on the 2^-53 grid.
  constexpr double unit() noexcept {
    return static_cast<double>(next() >> 11U) * 0x1.0p-53;
  }

 private:
  std::uint64_t state_;
};

/// n points uniform on the whole plane.
[[nodiscard]] constexpr std::vector<core::MercatorPoint> uniform_points(
    std::uint64_t seed, std::size_t n) {
  SplitMix rng{seed};
  std::vector<core::MercatorPoint> out;
  out.reserve(n);
  for (std::size_t i = 0; i < n; ++i) {
    const double x = rng.unit();
    const double y = rng.unit();
    out.push_back(*core::MercatorPoint::make({.x = x, .y = y}));
  }
  return out;
}

/// `points` on the Mercator plane, in order.
[[nodiscard]] inline std::vector<core::MercatorPoint> projected(
    std::span<const core::Location> points) {
  return core::to_vector(points | std::views::transform(core::to_mercator));
}

[[nodiscard]] constexpr double squared_distance(core::MercatorPoint a,
                                                core::MercatorPoint b) {
  return core::detail::squared_mercator_distance(a.x(), a.y(), b.x(), b.y());
}

/// The nearest point within `radius` (compared as squares), lowest index on a
/// tie: a scan of every point.
/// The nearest of the points whose position `accept` takes, by scan.
template <class Accept>
[[nodiscard]] constexpr std::optional<core::Neighbor> brute_nearest(
    std::span<const core::MercatorPoint> points, core::MercatorPoint center,
    core::MercatorDistance radius, Accept accept) {
  const double limit = radius.world_widths() * radius.world_widths();
  std::optional<std::pair<double, std::uint32_t>> best;
  for (std::size_t i = 0; i < points.size(); ++i) {
    const std::pair found{squared_distance(center, points[i]),
                          static_cast<std::uint32_t>(i)};
    if (found.first <= limit and accept(found.second) and
        (not best or found < *best)) {
      best = found;
    }
  }
  return best.transform([](const std::pair<double, std::uint32_t>& b) {
    return core::Neighbor{.index = b.second,
                          .distance = *core::MercatorDistance::in_world_widths(
                              core::detail::square_root(b.first))};
  });
}

[[nodiscard]] constexpr std::optional<core::Neighbor> brute_nearest(
    std::span<const core::MercatorPoint> points, core::MercatorPoint center,
    core::MercatorDistance radius) {
  return brute_nearest(points, center, radius,
                       [](std::uint32_t) { return true; });
}

/// The positions 0 .. points.size() - 1 that satisfy `keep`, ascending.
template <class Keep>
[[nodiscard]] constexpr std::vector<std::uint32_t> positions_where(
    std::span<const core::MercatorPoint> points, Keep keep) {
  return core::to_vector(
      std::views::iota(std::uint32_t{0},
                       static_cast<std::uint32_t>(points.size())) |
      std::views::filter(
          [points, &keep](std::uint32_t i) { return keep(points[i]); }));
}

/// The indices of the points within `radius`, ascending.
[[nodiscard]] constexpr std::vector<std::uint32_t> brute_within(
    std::span<const core::MercatorPoint> points, core::MercatorPoint center,
    core::MercatorDistance radius) {
  const double limit = radius.world_widths() * radius.world_widths();
  return positions_where(points, [center, limit](core::MercatorPoint p) {
    return squared_distance(center, p) <= limit;
  });
}

/// The indices of the points in `box`, ascending.
[[nodiscard]] constexpr std::vector<std::uint32_t> brute_in(
    std::span<const core::MercatorPoint> points, const core::MercatorBox& box) {
  return positions_where(
      points, [&box](core::MercatorPoint p) { return box.contains(p); });
}

/// What for_each_within reports, ascending by index. Fails (returns
/// nullopt) if a reported distance is not the distance of that point.
[[nodiscard]] constexpr std::optional<std::vector<std::uint32_t>>
indexed_within(const core::PointIndex& index,
               std::span<const core::MercatorPoint> points,
               core::MercatorPoint center, core::MercatorDistance radius) {
  std::vector<std::uint32_t> out;
  bool distances_match = true;
  index.for_each_within(center, radius, [&](core::Neighbor n) {
    out.push_back(n.index);
    distances_match =
        distances_match and
        n.distance == core::distance_in_mercator(center, points[n.index]);
  });
  if (not distances_match) {
    return std::nullopt;
  }
  std::ranges::sort(out);
  return out;
}

/// What for_each_in reports, ascending by index.
[[nodiscard]] constexpr std::vector<std::uint32_t> indexed_in(
    const core::PointIndex& index, const core::MercatorBox& box) {
  std::vector<std::uint32_t> out;
  index.for_each_in(box, [&out](std::uint32_t i) { out.push_back(i); });
  std::ranges::sort(out);
  return out;
}

[[nodiscard]] constexpr core::MercatorPoint mercator(double x, double y) {
  return *core::MercatorPoint::make({.x = x, .y = y});
}

[[nodiscard]] constexpr core::MercatorDistance world_widths(double d) {
  return *core::MercatorDistance::in_world_widths(d);
}

/// The box from `west` east to `east` (across the antimeridian when east <
/// west), north to south.
[[nodiscard]] constexpr core::MercatorBox box_between(double west, double east,
                                                      double north,
                                                      double south) {
  const double width = east >= west ? east - west : east + 1.0 - west;
  return *core::MercatorBox::make(
      {.west = west, .width = width, .north = north, .south = south});
}

}  // namespace mov::test
