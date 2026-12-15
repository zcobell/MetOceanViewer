// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// STATIC_REQUIRE checks for mov/core/mercator.hpp and mov/core/point_index.hpp:
// the Mercator value types, and a PointIndex built and searched at compile
// time against a brute-force scan.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>
#include <vector>

#include "mov/core/mercator.hpp"
#include "mov/core/point_index.hpp"
#include "point_index_helpers.hpp"
#include "test_helpers.hpp"

using mov::core::MercatorBox;
using mov::core::MercatorBoxError;
using mov::core::MercatorDistance;
using mov::core::MercatorDistanceError;
using mov::core::MercatorError;
using mov::core::MercatorPoint;
using mov::core::MercatorXy;
using mov::core::Neighbor;
using mov::core::PointIndex;
using mov::test::infinity;
using mov::test::mercator;
using mov::test::quiet_nan;
using mov::test::world_widths;

namespace {

constexpr auto box(MercatorPoint north_west, MercatorPoint south_east) {
  return *MercatorBox::make(north_west, south_east);
}

// Three leaves deep: 150 points split into 75 and 74, each split again.
constexpr std::size_t tree_size = 150;

// Every query below, on the index and by brute force, over one point set.
constexpr bool index_matches_brute_force(std::uint64_t seed) {
  const auto points = mov::test::uniform_points(seed, tree_size);
  const PointIndex index = PointIndex::build(std::span{points});
  if (index.size() != tree_size) {
    return false;
  }
  mov::test::SplitMix rng{seed + 1};
  // Few enough queries to stay inside Clang's 1,048,576 constexpr steps;
  // test_point_index.cpp runs thousands at run time.
  constexpr std::array radii{0.0, 0.05, 0.4};
  for (int q = 0; q < 2; ++q) {
    const MercatorPoint center = mercator(rng.unit(), rng.unit());
    for (const double r : radii) {
      const MercatorDistance radius = world_widths(r);
      if (index.nearest_in_mercator(center, radius) !=
          mov::test::brute_nearest(points, center, radius)) {
        return false;
      }
      if (mov::test::indexed_within(index, points, center, radius) !=
          mov::test::brute_within(points, center, radius)) {
        return false;
      }
    }
    const MercatorPoint corner = mercator(rng.unit(), rng.unit());
    const MercatorBox plain =
        box(mercator(center.x() < corner.x() ? center.x() : corner.x(),
                     center.y() < corner.y() ? center.y() : corner.y()),
            mercator(center.x() < corner.x() ? corner.x() : center.x(),
                     center.y() < corner.y() ? corner.y() : center.y()));
    const MercatorBox wrapped = box(mercator(plain.east(), plain.north()),
                                    mercator(plain.west(), plain.south()));
    for (const MercatorBox& b : {plain, wrapped}) {
      if (mov::test::indexed_in(index, b) != mov::test::brute_in(points, b)) {
        return false;
      }
    }
  }
  return true;
}

}  // namespace

TEST_CASE("Mercator types are value types", "[core][geometry][constexpr]") {
  STATIC_REQUIRE(std::regular<MercatorXy>);
  STATIC_REQUIRE(std::is_aggregate_v<MercatorXy>);
  STATIC_REQUIRE(std::is_trivially_copyable_v<MercatorPoint>);
  STATIC_REQUIRE(std::is_trivially_copyable_v<MercatorDistance>);
  STATIC_REQUIRE(std::is_trivially_copyable_v<MercatorBox>);
  STATIC_REQUIRE(std::is_trivially_copyable_v<Neighbor>);
  STATIC_REQUIRE(std::equality_comparable<MercatorPoint>);
  STATIC_REQUIRE(std::totally_ordered<MercatorDistance>);
  STATIC_REQUIRE(std::equality_comparable<MercatorBox>);
  STATIC_REQUIRE(std::equality_comparable<Neighbor>);
  // Only make() builds them.
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<MercatorPoint>);
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<MercatorDistance>);
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<MercatorBox>);
  STATIC_REQUIRE_FALSE(std::is_constructible_v<MercatorDistance, double>);
  STATIC_REQUIRE_FALSE(std::is_constructible_v<MercatorPoint, MercatorXy>);
  // An index is a regular value; the default one is empty.
  STATIC_REQUIRE(std::regular<PointIndex>);
  STATIC_REQUIRE(PointIndex{}.empty());
}

TEST_CASE("MercatorPoint::make: x in [0, 1), y in [0, 1]",
          "[core][geometry][constexpr]") {
  STATIC_REQUIRE(MercatorPoint::make({.x = 0.0, .y = 0.0}).has_value());
  STATIC_REQUIRE(MercatorPoint::make({.x = 0.25, .y = 1.0})->x() == 0.25);
  STATIC_REQUIRE(MercatorPoint::make({.x = 0.25, .y = 1.0})->y() == 1.0);
  STATIC_REQUIRE(MercatorPoint::make({.x = 0.999999, .y = 0.5}).has_value());
  STATIC_REQUIRE(MercatorPoint::make({.x = 1.0, .y = 0.5}).error() ==
                 MercatorError::x_out_of_range);
  STATIC_REQUIRE(MercatorPoint::make({.x = -0.000001, .y = 0.5}).error() ==
                 MercatorError::x_out_of_range);
  STATIC_REQUIRE(MercatorPoint::make({.x = 0.5, .y = 1.000001}).error() ==
                 MercatorError::y_out_of_range);
  STATIC_REQUIRE(MercatorPoint::make({.x = 0.5, .y = -0.000001}).error() ==
                 MercatorError::y_out_of_range);
  STATIC_REQUIRE(MercatorPoint::make({.x = quiet_nan, .y = 0.5}).error() ==
                 MercatorError::not_finite);
  STATIC_REQUIRE(MercatorPoint::make({.x = 0.5, .y = -infinity}).error() ==
                 MercatorError::not_finite);
  // Non-finite is reported before range.
  STATIC_REQUIRE(MercatorPoint::make({.x = 7.0, .y = infinity}).error() ==
                 MercatorError::not_finite);
}

TEST_CASE("MercatorDistance::make: finite and not negative",
          "[core][geometry][constexpr]") {
  STATIC_REQUIRE(MercatorDistance::make(0.0)->world_widths() == 0.0);
  STATIC_REQUIRE(MercatorDistance::make(2.5)->world_widths() == 2.5);
  STATIC_REQUIRE(MercatorDistance::make(-0.0).has_value());
  STATIC_REQUIRE(MercatorDistance::make(-1e-300).error() ==
                 MercatorDistanceError::negative);
  STATIC_REQUIRE(MercatorDistance::make(quiet_nan).error() ==
                 MercatorDistanceError::not_finite);
  STATIC_REQUIRE(MercatorDistance::make(infinity).error() ==
                 MercatorDistanceError::not_finite);
  STATIC_REQUIRE(world_widths(0.1) < world_widths(0.2));
  STATIC_REQUIRE(world_widths(0.2) == world_widths(0.2));
}

TEST_CASE("distance_in_mercator goes the shorter way round",
          "[core][geometry][constexpr]") {
  using mov::core::distance_in_mercator;
  // 3-4-5 triangles, exact at compile time and at run time.
  STATIC_REQUIRE(
      distance_in_mercator(mercator(0.5, 0.5), mercator(0.875, 0.0)) ==
      world_widths(0.625));
  STATIC_REQUIRE(
      distance_in_mercator(mercator(0.25, 0.5), mercator(0.25, 0.5)) ==
      world_widths(0.0));
  // Across the antimeridian: 0.0625 + 0.0625 apart, not 0.875.
  STATIC_REQUIRE(
      distance_in_mercator(mercator(0.0625, 0.5), mercator(0.9375, 0.5)) ==
      world_widths(0.125));
  STATIC_REQUIRE(
      distance_in_mercator(mercator(0.9375, 0.5), mercator(0.0625, 0.5)) ==
      world_widths(0.125));
  // Half a world either way is the farthest x gets.
  STATIC_REQUIRE(distance_in_mercator(mercator(0.0, 0.0), mercator(0.5, 0.0)) ==
                 world_widths(0.5));
}

TEST_CASE("square_root at compile time", "[core][geometry][constexpr]") {
  using mov::core::detail::square_root;
  STATIC_REQUIRE(square_root(0.0) == 0.0);
  STATIC_REQUIRE(square_root(1.0) == 1.0);
  STATIC_REQUIRE(square_root(4.0) == 2.0);
  STATIC_REQUIRE(square_root(0.390625) == 0.625);
  STATIC_REQUIRE(square_root(0x1.0p-1000) == 0x1.0p-500);
  STATIC_REQUIRE(square_root(1e300) > 0.99999999999e150);
  STATIC_REQUIRE(square_root(1e300) < 1.00000000001e150);
  STATIC_REQUIRE(mov::test::near(square_root(2.0), 1.4142135623730951, 3e-16));
}

TEST_CASE("MercatorBox: corners, and the antimeridian",
          "[core][geometry][constexpr]") {
  constexpr MercatorBox plain = box(mercator(0.2, 0.3), mercator(0.4, 0.6));
  STATIC_REQUIRE(not plain.crosses_antimeridian());
  STATIC_REQUIRE(plain.west() == 0.2);
  STATIC_REQUIRE(plain.east() == 0.4);
  STATIC_REQUIRE(plain.north() == 0.3);
  STATIC_REQUIRE(plain.south() == 0.6);
  // Closed on every side.
  STATIC_REQUIRE(plain.contains(mercator(0.2, 0.3)));
  STATIC_REQUIRE(plain.contains(mercator(0.4, 0.6)));
  STATIC_REQUIRE(plain.contains(mercator(0.3, 0.45)));
  STATIC_REQUIRE_FALSE(plain.contains(mercator(0.41, 0.45)));
  STATIC_REQUIRE_FALSE(plain.contains(mercator(0.3, 0.61)));
  STATIC_REQUIRE_FALSE(plain.contains(mercator(0.3, 0.29)));

  constexpr MercatorBox wrapped = box(mercator(0.9, 0.3), mercator(0.1, 0.6));
  STATIC_REQUIRE(wrapped.crosses_antimeridian());
  STATIC_REQUIRE(wrapped.contains(mercator(0.95, 0.4)));
  STATIC_REQUIRE(wrapped.contains(mercator(0.0, 0.4)));
  STATIC_REQUIRE(wrapped.contains(mercator(0.1, 0.4)));
  STATIC_REQUIRE_FALSE(wrapped.contains(mercator(0.5, 0.4)));
  STATIC_REQUIRE_FALSE(wrapped.contains(mercator(0.95, 0.7)));

  // A point box, and a box with its corners swapped north-south.
  STATIC_REQUIRE(
      box(mercator(0.5, 0.5), mercator(0.5, 0.5)).contains(mercator(0.5, 0.5)));
  STATIC_REQUIRE(
      MercatorBox::make(mercator(0.2, 0.6), mercator(0.4, 0.3)).error() ==
      MercatorBoxError::north_below_south);
}

TEST_CASE("PointIndex at compile time: empty and one point",
          "[core][geometry][constexpr]") {
  STATIC_REQUIRE([] {
    const PointIndex index =
        PointIndex::build(std::span<const MercatorPoint>{});
    return index.empty() and
           not index.nearest_in_mercator(mercator(0.5, 0.5),
                                         world_widths(2.0)) and
           mov::test::indexed_in(index,
                                 box(mercator(0.0, 0.0), mercator(0.9, 1.0)))
               .empty();
  }());
  STATIC_REQUIRE([] {
    const std::array one{mercator(0.25, 0.75)};
    const PointIndex index = PointIndex::build(std::span{one});
    const auto hit =
        index.nearest_in_mercator(mercator(0.25, 0.5), world_widths(0.25));
    const auto miss =
        index.nearest_in_mercator(mercator(0.25, 0.5), world_widths(0.24));
    return index.size() == 1 and
           hit == Neighbor{.index = 0, .distance = world_widths(0.25)} and
           not miss;
  }());
}

TEST_CASE("PointIndex at compile time: ties go to the lowest index",
          "[core][geometry][constexpr]") {
  STATIC_REQUIRE([] {
    // 100 copies of one point, then one more beside it: every copy is as near
    // as the first, which must win; the leaf scan, the median and both halves
    // all see copies.
    std::vector<MercatorPoint> points(100, mercator(0.5, 0.5));
    points.push_back(mercator(0.5, 0.5625));
    const PointIndex index = PointIndex::build(std::span{points});
    const auto near =
        index.nearest_in_mercator(mercator(0.5, 0.5), world_widths(1.0));
    return near and near->index == 0 and near->distance == world_widths(0.0);
  }());
}

TEST_CASE("PointIndex at compile time matches a brute-force scan",
          "[core][geometry][constexpr]") {
  STATIC_REQUIRE(index_matches_brute_force(2026));
  STATIC_REQUIRE(index_matches_brute_force(71));
}
