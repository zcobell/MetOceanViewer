// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// STATIC_REQUIRE checks for mov/core/mercator.hpp and mov/core/point_index.hpp:
// the Mercator value types, and a PointIndex built and searched at compile
// time against a brute-force scan.

#include <algorithm>
#include <array>
#include <bit>
#include <catch2/catch_test_macros.hpp>
#include <compare>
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
using mov::core::detail::square_root;
using mov::test::infinity;
using mov::test::mercator;
using mov::test::quiet_nan;
using mov::test::world_widths;

namespace {

using mov::test::box_between;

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
    const auto [west, east] = std::minmax({center.x(), corner.x()});
    const auto [north, south] = std::minmax({center.y(), corner.y()});
    const MercatorBox plain = box_between(west, east, north, south);
    const MercatorBox wrapped = box_between(east, west, north, south);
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
  // -0.0 is in range and stored as +0.0.
  STATIC_REQUIRE(std::bit_cast<std::uint64_t>(
                     MercatorPoint::make({.x = -0.0, .y = -0.0})->x()) == 0U);
  STATIC_REQUIRE(std::bit_cast<std::uint64_t>(
                     MercatorPoint::make({.x = -0.0, .y = -0.0})->y()) == 0U);
}

TEST_CASE("MercatorDistance: finite and not negative",
          "[core][geometry][constexpr]") {
  using std::bit_cast;
  SECTION("in_world_widths") {
    STATIC_REQUIRE(MercatorDistance::in_world_widths(0.0)->world_widths() ==
                   0.0);
    STATIC_REQUIRE(MercatorDistance::in_world_widths(2.5)->world_widths() ==
                   2.5);
    STATIC_REQUIRE(MercatorDistance::in_world_widths(-1e-300).error() ==
                   MercatorDistanceError::negative);
    STATIC_REQUIRE(MercatorDistance::in_world_widths(quiet_nan).error() ==
                   MercatorDistanceError::not_finite);
    STATIC_REQUIRE(MercatorDistance::in_world_widths(infinity).error() ==
                   MercatorDistanceError::not_finite);
  }
  SECTION("-0.0 is stored as +0.0") {
    STATIC_REQUIRE(
        bit_cast<std::uint64_t>(
            MercatorDistance::in_world_widths(-0.0)->world_widths()) == 0U);
  }
  SECTION("of_pixels: pixels times world widths per pixel") {
    // 8 px in a 1024 px view one sixteenth of the world wide: 8 / 16384.
    STATIC_REQUIRE(MercatorDistance::of_pixels(8.0, 1.0 / 16384.0) ==
                   world_widths(0x1.0p-11));
    // A view 1000 px wide showing 0.3 world widths: no power of two.
    STATIC_REQUIRE(MercatorDistance::of_pixels(8.0, 0.3 / 1000.0) ==
                   world_widths(8.0 * (0.3 / 1000.0)));
    STATIC_REQUIRE(MercatorDistance::of_pixels(-1.0, 0.001).error() ==
                   MercatorDistanceError::negative);
    STATIC_REQUIRE(MercatorDistance::of_pixels(8.0, infinity).error() ==
                   MercatorDistanceError::not_finite);
    STATIC_REQUIRE(MercatorDistance::of_pixels(quiet_nan, 0.001).error() ==
                   MercatorDistanceError::not_finite);
    // An overflowing product is not_finite: test_geometry.cpp (GCC rejects
    // an overflow in a constant expression).
  }
  SECTION("a weak order") {
    STATIC_REQUIRE(world_widths(0.1) < world_widths(0.2));
    STATIC_REQUIRE(world_widths(0.2) == world_widths(0.2));
    STATIC_REQUIRE((world_widths(0.2) <=> world_widths(0.1)) ==
                   std::weak_ordering::greater);
    STATIC_REQUIRE((world_widths(0.2) <=> world_widths(0.2)) ==
                   std::weak_ordering::equivalent);
    STATIC_REQUIRE(
        std::same_as<decltype(world_widths(0.0) <=> world_widths(0.0)),
                     std::weak_ordering>);
  }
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

namespace {

// Whether square_root(V) is a constant expression.
template <double V>
constexpr bool root_is_constant =
    requires { typename std::integral_constant<double, square_root(V)>; };

}  // namespace

TEST_CASE("square_root at compile time", "[core][geometry][constexpr]") {
  STATIC_REQUIRE(square_root(0.0) == 0.0);
  STATIC_REQUIRE(square_root(1.0) == 1.0);
  STATIC_REQUIRE(square_root(4.0) == 2.0);
  STATIC_REQUIRE(square_root(0.390625) == 0.625);
  STATIC_REQUIRE(square_root(0x1.0p-1000) == 0x1.0p-500);
  // Correctly rounded, so these are std::sqrt's results to the bit.
  STATIC_REQUIRE(square_root(2.0) == 0x1.6a09e667f3bcdp+0);
  STATIC_REQUIRE(square_root(1e300) == 0x1.38d352e5096afp+498);
  STATIC_REQUIRE(square_root(0x1.0p-1074) == 0x1.0p-537);
  STATIC_REQUIRE(square_root(0x1.fffffffffffffp+1023) ==
                 0x1.fffffffffffffp+511);
  // -0.0 keeps its sign, as std::sqrt's does.
  STATIC_REQUIRE(std::bit_cast<std::uint64_t>(square_root(-0.0)) ==
                 mov::core::detail::double_sign_bit);
  // A negative or non-finite argument does not compile.
  STATIC_REQUIRE(root_is_constant<2.0>);
  STATIC_REQUIRE_FALSE(root_is_constant<-1.0>);
  STATIC_REQUIRE_FALSE(root_is_constant<infinity>);
}

TEST_CASE("MercatorBox::make: west, width, north, south",
          "[core][geometry][constexpr]") {
  using mov::core::MercatorEdges;
  SECTION("in range") {
    constexpr auto box = MercatorBox::make(
        {.west = 0.25, .width = 0.5, .north = 0.125, .south = 0.75});
    STATIC_REQUIRE(box->west() == 0.25);
    STATIC_REQUIRE(box->width() == 0.5);
    STATIC_REQUIRE(box->east() == 0.75);
    STATIC_REQUIRE(box->north() == 0.125);
    STATIC_REQUIRE(box->south() == 0.75);
    // Width 0 is a line; north == south a line the other way.
    STATIC_REQUIRE(MercatorBox::make(
                       {.west = 0.0, .width = 0.0, .north = 0.5, .south = 0.5})
                       .has_value());
  }
  SECTION("out of range") {
    constexpr auto error = [](MercatorEdges e) {
      return MercatorBox::make(e).error();
    };
    STATIC_REQUIRE(
        error({.west = 1.0, .width = 0.1, .north = 0.0, .south = 1.0}) ==
        MercatorBoxError::west_out_of_range);
    STATIC_REQUIRE(
        error({.west = -1e-17, .width = 0.1, .north = 0.0, .south = 1.0}) ==
        MercatorBoxError::west_out_of_range);
    STATIC_REQUIRE(error({.west = 0.5,
                          .width = 1.0 + 0x1.0p-52,
                          .north = 0.0,
                          .south = 1.0}) ==
                   MercatorBoxError::width_out_of_range);
    STATIC_REQUIRE(
        error({.west = 0.5, .width = -0.1, .north = 0.0, .south = 1.0}) ==
        MercatorBoxError::width_out_of_range);
    STATIC_REQUIRE(
        error({.west = 0.5, .width = 0.1, .north = -0.1, .south = 1.0}) ==
        MercatorBoxError::y_out_of_range);
    STATIC_REQUIRE(
        error({.west = 0.5, .width = 0.1, .north = 0.0, .south = 1.5}) ==
        MercatorBoxError::y_out_of_range);
    STATIC_REQUIRE(
        error({.west = 0.5, .width = 0.1, .north = 0.6, .south = 0.3}) ==
        MercatorBoxError::north_below_south);
    STATIC_REQUIRE(
        error({.west = quiet_nan, .width = 0.1, .north = 0.0, .south = 1.0}) ==
        MercatorBoxError::not_finite);
    STATIC_REQUIRE(
        error({.west = 0.5, .width = infinity, .north = 0.0, .south = 1.0}) ==
        MercatorBoxError::not_finite);
  }
}

TEST_CASE("MercatorBox: the whole world round", "[core][geometry][constexpr]") {
  SECTION("width exactly 1 holds every x, whatever west is") {
    constexpr MercatorBox from_zero = *MercatorBox::make(
        {.west = 0.0, .width = 1.0, .north = 0.0, .south = 1.0});
    STATIC_REQUIRE(from_zero.spans_world());
    STATIC_REQUIRE(not from_zero.crosses_antimeridian());
    STATIC_REQUIRE(from_zero.contains(mercator(0.0, 0.5)));
    STATIC_REQUIRE(from_zero.contains(mercator(0.999999, 0.5)));
    // west + 1 rounds to 1 for a tiny west; x below west is still inside.
    constexpr MercatorBox from_tiny = *MercatorBox::make(
        {.west = 1e-17, .width = 1.0, .north = 0.0, .south = 1.0});
    STATIC_REQUIRE(from_tiny.east() == 1.0);
    STATIC_REQUIRE(from_tiny.contains(mercator(1e-18, 0.5)));
    STATIC_REQUIRE(from_tiny.contains(mercator(0.0, 0.5)));
  }
  SECTION("width 1 - 2^-52 misses only the gap before west") {
    // east = 1.5 - 2^-52 exactly, so the box goes on to 0.5 - 2^-52.
    constexpr MercatorBox almost = *MercatorBox::make(
        {.west = 0.5, .width = 1.0 - 0x1.0p-52, .north = 0.0, .south = 1.0});
    STATIC_REQUIRE(not almost.spans_world());
    STATIC_REQUIRE(almost.crosses_antimeridian());
    STATIC_REQUIRE(almost.contains(mercator(0.25, 0.5)));
    STATIC_REQUIRE(almost.contains(mercator(0.5, 0.5)));
    STATIC_REQUIRE(almost.contains(mercator(0.5 - 0x1.0p-52, 0.5)));
    STATIC_REQUIRE_FALSE(almost.contains(mercator(0.5 - 0x1.0p-53, 0.5)));
  }
}

TEST_CASE("MercatorBox::of_view: center plus and minus half the extent",
          "[core][geometry][constexpr]") {
  using mov::core::MercatorView;
  SECTION("an ordinary view") {
    constexpr auto box = MercatorBox::of_view(
        {.center_x = 0.25, .center_y = 0.5, .width = 0.125, .height = 0.0625});
    STATIC_REQUIRE(*box == box_between(0.1875, 0.3125, 0.46875, 0.53125));
  }
  SECTION("x wraps once, from any unwrapped center") {
    STATIC_REQUIRE(MercatorBox::of_view({.center_x = 2.25,
                                         .center_y = 0.5,
                                         .width = 0.125,
                                         .height = 0.0625})
                       ->west() == 0.1875);
    constexpr auto across = MercatorBox::of_view(
        {.center_x = -0.03125, .center_y = 0.5, .width = 0.125, .height = 0.0});
    STATIC_REQUIRE(across->west() == 0.90625);
    STATIC_REQUIRE(across->crosses_antimeridian());
    STATIC_REQUIRE(across->contains(mercator(0.03125, 0.5)));
    STATIC_REQUIRE_FALSE(across->contains(mercator(0.0313, 0.5)));
  }
  SECTION("an unwrapped west of -1e-17 reduces to 1, which is 0") {
    // -1e-17 - floor(-1e-17) = 1 - 1e-17, which rounds to 1.0.
    constexpr auto line = MercatorBox::of_view(
        {.center_x = -1e-17, .center_y = 0.5, .width = 0.0, .height = 0.0});
    STATIC_REQUIRE(line->west() == 0.0);
    STATIC_REQUIRE(line->width() == 0.0);
    STATIC_REQUIRE(line->contains(mercator(0.0, 0.5)));
  }
  SECTION("a view one world wide or wider is the whole world") {
    STATIC_REQUIRE(
        MercatorBox::of_view(
            {.center_x = 0.3, .center_y = 0.5, .width = 1.0, .height = 0.2})
            ->spans_world());
    STATIC_REQUIRE(MercatorBox::of_view({.center_x = 0.3,
                                         .center_y = 0.5,
                                         .width = 1.0 + 0x1.0p-52,
                                         .height = 0.2})
                       ->spans_world());
    // Zoom 0 to 1 in a 1600 px window centered on Greenwich: 1600 / 512 and
    // 1600 / 1024 world widths, and every y.
    constexpr auto zoom_0 = MercatorBox::of_view(
        {.center_x = 0.5, .center_y = 0.5, .width = 3.125, .height = 1.953125});
    STATIC_REQUIRE(
        *zoom_0 ==
        *MercatorBox::make(
            {.west = 0.0, .width = 1.0, .north = 0.0, .south = 1.0}));
    STATIC_REQUIRE(MercatorBox::of_view({.center_x = 0.5,
                                         .center_y = 0.5,
                                         .width = 1.5625,
                                         .height = 0.9765625})
                       ->spans_world());
  }
  SECTION("y is clamped to the world") {
    constexpr auto top = MercatorBox::of_view(
        {.center_x = 0.5, .center_y = 0.0, .width = 0.25, .height = 0.5});
    STATIC_REQUIRE(top->north() == 0.0);
    STATIC_REQUIRE(top->south() == 0.25);
    constexpr auto bottom = MercatorBox::of_view(
        {.center_x = 0.5, .center_y = 1.5, .width = 0.25, .height = 0.5});
    STATIC_REQUIRE(bottom->north() == 1.0);
    STATIC_REQUIRE(bottom->south() == 1.0);
  }
  SECTION("errors") {
    STATIC_REQUIRE(
        MercatorBox::of_view(
            {.center_x = 0.5, .center_y = 0.5, .width = -0.1, .height = 0.1})
            .error() == MercatorBoxError::negative_extent);
    STATIC_REQUIRE(
        MercatorBox::of_view(
            {.center_x = 0.5, .center_y = 0.5, .width = 0.1, .height = -0.1})
            .error() == MercatorBoxError::negative_extent);
    STATIC_REQUIRE(MercatorBox::of_view({.center_x = infinity,
                                         .center_y = 0.5,
                                         .width = 0.1,
                                         .height = 0.1})
                       .error() == MercatorBoxError::not_finite);
    STATIC_REQUIRE(MercatorBox::of_view({.center_x = 0.5,
                                         .center_y = 0.5,
                                         .width = quiet_nan,
                                         .height = 0.1})
                       .error() == MercatorBoxError::not_finite);
  }
}

TEST_CASE("MercatorBox: closed, and across the antimeridian",
          "[core][geometry][constexpr]") {
  constexpr MercatorBox plain = box_between(0.2, 0.4, 0.3, 0.6);
  STATIC_REQUIRE(not plain.crosses_antimeridian());
  STATIC_REQUIRE(plain.west() == 0.2);
  STATIC_REQUIRE(plain.north() == 0.3);
  STATIC_REQUIRE(plain.south() == 0.6);
  // Closed on every side.
  STATIC_REQUIRE(plain.contains(mercator(0.2, 0.3)));
  STATIC_REQUIRE(plain.contains(mercator(0.4, 0.6)));
  STATIC_REQUIRE(plain.contains(mercator(0.3, 0.45)));
  STATIC_REQUIRE_FALSE(plain.contains(mercator(0.41, 0.45)));
  STATIC_REQUIRE_FALSE(plain.contains(mercator(0.3, 0.61)));
  STATIC_REQUIRE_FALSE(plain.contains(mercator(0.3, 0.29)));

  constexpr MercatorBox wrapped = box_between(0.9, 0.1, 0.3, 0.6);
  STATIC_REQUIRE(wrapped.crosses_antimeridian());
  STATIC_REQUIRE(wrapped.contains(mercator(0.95, 0.4)));
  STATIC_REQUIRE(wrapped.contains(mercator(0.0, 0.4)));
  STATIC_REQUIRE(wrapped.contains(mercator(0.1, 0.4)));
  STATIC_REQUIRE_FALSE(wrapped.contains(mercator(0.5, 0.4)));
  STATIC_REQUIRE_FALSE(wrapped.contains(mercator(0.95, 0.7)));

  // A point box.
  STATIC_REQUIRE(box_between(0.5, 0.5, 0.5, 0.5).contains(mercator(0.5, 0.5)));
  // An east edge exactly on the antimeridian holds x = 0, which is x = 1.
  constexpr MercatorBox to_edge = box_between(0.75, 0.0, 0.0, 1.0);
  STATIC_REQUIRE(to_edge.east() == 1.0);
  STATIC_REQUIRE(not to_edge.crosses_antimeridian());
  STATIC_REQUIRE(to_edge.contains(mercator(0.0, 0.5)));
  STATIC_REQUIRE_FALSE(to_edge.contains(mercator(0x1.0p-52, 0.5)));
}

TEST_CASE("PointIndex at compile time: empty and one point",
          "[core][geometry][constexpr]") {
  STATIC_REQUIRE([] {
    const PointIndex index =
        PointIndex::build(std::span<const MercatorPoint>{});
    return index.empty() and
           not index.nearest_in_mercator(mercator(0.5, 0.5),
                                         world_widths(2.0)) and
           mov::test::indexed_in(index, box_between(0.0, 0.9, 0.0, 1.0))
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

TEST_CASE(
    "PointIndex at compile time: a limit equal to a distance across the "
    "antimeridian",
    "[core][geometry][constexpr][regression]") {
  // The subtree bound once rounded differently from the points' distance
  // and sat an ulp above it, so an inclusive limit pruned subtrees of
  // copies at exactly that distance: nearest returned index 1, and within
  // found 136 of 264.
  STATIC_REQUIRE([] {
    const std::vector<MercatorPoint> points(264, mercator(0.75, 0.5));
    const PointIndex index = PointIndex::build(std::span{points});
    const MercatorPoint center = mercator(0.00025, 0.5);
    const MercatorDistance d =
        mov::core::distance_in_mercator(center, points[0]);
    const auto near = index.nearest_in_mercator(center, d);
    const auto within = mov::test::indexed_within(index, points, center, d)
                            .value_or(std::vector<std::uint32_t>{});
    return near == Neighbor{.index = 0, .distance = d} and
           within.size() == points.size();
  }());
}

TEST_CASE("PointIndex at compile time matches a brute-force scan",
          "[core][geometry][constexpr]") {
  STATIC_REQUIRE(index_matches_brute_force(2026));
  STATIC_REQUIRE(index_matches_brute_force(71));
}
