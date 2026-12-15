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
#include <span>
#include <vector>

#include "mov/core/detail/numeric.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/point_index.hpp"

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

[[nodiscard]] constexpr double squared_distance(core::MercatorPoint a,
                                                core::MercatorPoint b) {
  return core::detail::squared_mercator_distance(a.x(), a.y(), b.x(), b.y());
}

/// The nearest point within `radius` (compared as squares), lowest index on a
/// tie: a scan of every point.
[[nodiscard]] constexpr std::optional<core::Neighbor> brute_nearest(
    std::span<const core::MercatorPoint> points, core::MercatorPoint center,
    core::MercatorDistance radius) {
  const double limit = radius.world_widths() * radius.world_widths();
  std::optional<std::uint32_t> best;
  double best_sq = 0.0;
  for (std::size_t i = 0; i < points.size(); ++i) {
    const double d_sq = squared_distance(center, points[i]);
    if (d_sq <= limit and (not best or d_sq < best_sq)) {
      best = static_cast<std::uint32_t>(i);
      best_sq = d_sq;
    }
  }
  if (not best) {
    return std::nullopt;
  }
  return core::Neighbor{.index = *best,
                        .distance = *core::MercatorDistance::make(
                            core::detail::square_root(best_sq))};
}

/// The indices of the points within `radius`, ascending.
[[nodiscard]] constexpr std::vector<std::uint32_t> brute_within(
    std::span<const core::MercatorPoint> points, core::MercatorPoint center,
    core::MercatorDistance radius) {
  const double limit = radius.world_widths() * radius.world_widths();
  std::vector<std::uint32_t> out;
  for (std::size_t i = 0; i < points.size(); ++i) {
    if (squared_distance(center, points[i]) <= limit) {
      out.push_back(static_cast<std::uint32_t>(i));
    }
  }
  return out;
}

/// The indices of the points in `box`, ascending.
[[nodiscard]] constexpr std::vector<std::uint32_t> brute_in(
    std::span<const core::MercatorPoint> points, const core::MercatorBox& box) {
  std::vector<std::uint32_t> out;
  for (std::size_t i = 0; i < points.size(); ++i) {
    if (box.contains(points[i])) {
      out.push_back(static_cast<std::uint32_t>(i));
    }
  }
  return out;
}

/// What for_each_within reports, ascending by index. Fails (returns
/// nullopt) if a reported distance is not the distance of that point.
[[nodiscard]] constexpr std::optional<std::vector<std::uint32_t>>
indexed_within(const core::PointIndex& index,
               std::span<const core::MercatorPoint> points,
               core::MercatorPoint center, core::MercatorDistance radius) {
  std::vector<std::uint32_t> out;
  bool distances_match = true;
  index.for_each_within(
      center, radius, [&](std::uint32_t i, core::MercatorDistance d) {
        out.push_back(i);
        distances_match = distances_match and
                          d == core::distance_in_mercator(center, points[i]);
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
  return *core::MercatorDistance::make(d);
}

}  // namespace mov::test
