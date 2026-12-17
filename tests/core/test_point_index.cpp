// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// PointIndex against a brute-force scan on seeded random point sets, and its
// edge cases on real positions: the antimeridian, the poles, duplicates, the
// empty index and a single point.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/to_vector.hpp"
#include "point_index_helpers.hpp"

namespace core = mov::core;
using core::Location;
using core::MercatorBox;
using core::MercatorDistance;
using core::MercatorPoint;
using core::Neighbor;
using core::PointIndex;
using mov::test::mercator;
using mov::test::projected;
using mov::test::SplitMix;
using mov::test::world_widths;

namespace {

Location at(double lat, double lon) {
  return Location::make({.lat = lat, .lon = lon}).value();
}

// Points on a coarse grid (many exact duplicates) near the antimeridian and
// both poles, where the wrap and the clamp put points on the edges.
std::vector<MercatorPoint> edge_heavy_points(std::uint64_t seed,
                                             std::size_t n) {
  SplitMix rng{seed};
  std::vector<MercatorPoint> out;
  out.reserve(n);
  for (std::size_t i = 0; i < n; ++i) {
    const auto x_step = static_cast<double>(rng.next() % 64U);
    const auto y_step = static_cast<double>(rng.next() % 33U);
    // x in {0, ..., 0.0315} or {0.9685, ..., 0.9995}; y in {0, ..., 1}.
    const double x = rng.next() % 2U == 0U ? x_step / 2000.0
                                           : 1.0 - ((x_step + 1.0) / 2000.0);
    out.push_back(mercator(x, y_step / 32.0));
  }
  return out;
}

std::optional<std::uint32_t> index_of(const std::optional<Neighbor>& n) {
  return n.transform([](const Neighbor& found) { return found.index; });
}

MercatorBox random_box(SplitMix& rng) {
  const double x0 = rng.unit();
  const double x1 = rng.unit();
  const auto [north, south] = std::minmax({rng.unit(), rng.unit()});
  // West and east in either order: half the boxes cross the antimeridian.
  return mov::test::box_between(x0, x1, north, south);
}

// A query center: every fourth one of the points, so zero distances occur;
// every fourth on the row of one of the points but elsewhere in x, so ties
// in y meet the wrap; the rest anywhere.
MercatorPoint query_center(std::span<const MercatorPoint> points, int q,
                           SplitMix& rng) {
  if (points.empty() or q % 4 >= 2) {
    return mercator(rng.unit(), rng.unit());
  }
  const MercatorPoint site = points[rng.next() % points.size()];
  return q % 4 == 0 ? site : mercator(rng.unit(), site.y());
}

void check_queries(const PointIndex& index,
                   std::span<const MercatorPoint> points, MercatorPoint center,
                   MercatorDistance radius) {
  CAPTURE(radius.world_widths(), center.x(), center.y());
  // One scan for the reach; the filtered oracle searches only within it.
  const std::vector<std::uint32_t> within =
      mov::test::brute_within(points, center, radius);
  CHECK(index.nearest_in_mercator(center, radius) ==
        mov::test::brute_nearest(points, center, radius));
  // Filtered: a third of the points, and none. The predicate is asked at
  // most once per point within the radius.
  const auto every_third = [](std::uint32_t i) { return i % 3U == 1U; };
  const std::vector<std::uint32_t> kept =
      core::to_vector(within | std::views::filter(every_third));
  const std::vector<MercatorPoint> kept_points = core::to_vector(
      kept | std::views::transform([&](std::uint32_t i) { return points[i]; }));
  // kept is ascending, so the lowest kept position is the lowest index.
  const auto kept_nearest =
      mov::test::brute_nearest(kept_points, center, radius)
          .transform([&](const core::Neighbor& n) {
            return core::Neighbor{.index = kept[n.index],
                                  .distance = n.distance};
          });
  std::size_t asked = 0;
  CHECK(index.nearest_in_mercator(center, radius, [&](std::uint32_t i) {
    ++asked;
    return every_third(i);
  }) == kept_nearest);
  CHECK(asked <= within.size());
  CHECK(not index.nearest_in_mercator(center, radius,
                                      [](std::uint32_t) { return false; }));
  CHECK(mov::test::indexed_within(index, points, center, radius) == within);
}

// Every kind of query at many centers and radii, on the index and by scan.
void check_against_brute_force(std::span<const MercatorPoint> points,
                               std::uint64_t seed) {
  const PointIndex index = PointIndex::build(points);
  REQUIRE(index.size() == points.size());
  SplitMix rng{seed};
  constexpr std::array radii{0.0, 1e-4, 3e-3, 0.02, 0.1, 0.4, 0.75};
  for (int q = 0; q < 40; ++q) {
    CAPTURE(q);
    const MercatorPoint center = query_center(points, q, rng);
    for (const double r : radii) {
      check_queries(index, points, center, world_widths(r));
    }
    // A limit exactly at one point's distance, where an inclusive
    // comparison decides and a bound an ulp too high would prune.
    if (not points.empty()) {
      const MercatorPoint target = points[rng.next() % points.size()];
      check_queries(index, points, center,
                    core::distance_in_mercator(center, target));
    }
    const MercatorBox b = random_box(rng);
    CAPTURE(b.west(), b.width(), b.north(), b.south());
    CHECK(mov::test::indexed_in(index, b) == mov::test::brute_in(points, b));
  }
}

}  // namespace

namespace {

// Sizes around the leaf size and well past it. One test case per seed keeps
// each under the ctest timeout in the coverage build.
void check_uniform(std::uint64_t seed) {
  const std::size_t n =
      GENERATE(std::size_t{0}, std::size_t{1}, std::size_t{2}, std::size_t{63},
               std::size_t{64}, std::size_t{65}, std::size_t{129},
               std::size_t{1000}, std::size_t{20000});
  CAPTURE(n, seed);
  const auto points = mov::test::uniform_points(seed, n);
  check_against_brute_force(points, seed * 7);
}

}  // namespace

TEST_CASE("PointIndex matches a brute-force scan on uniform points (seed 1)",
          "[core][point_index]") {
  check_uniform(1);
}

TEST_CASE(
    "PointIndex matches a brute-force scan on uniform points (seed 20261215)",
    "[core][point_index]") {
  check_uniform(20261215);
}

TEST_CASE("PointIndex matches a brute-force scan on duplicates at the edges",
          "[core][point_index]") {
  const std::size_t n = GENERATE(std::size_t{100}, std::size_t{5000});
  const std::uint64_t seed = GENERATE(std::uint64_t{3}, std::uint64_t{71});
  CAPTURE(n, seed);
  const auto points = edge_heavy_points(seed, n);
  check_against_brute_force(points, seed + 11);
}

TEST_CASE("PointIndex: copies at a limit equal to their distance",
          "[core][point_index][antimeridian][regression]") {
  // Identical points across the antimeridian from the query, at exactly the
  // limit. The subtree bound once rounded differently from the points' own
  // distance and sat an ulp above it, which pruned subtrees of copies:
  // nearest returned 1, and within found 136 of 264.
  const std::size_t n = GENERATE(std::size_t{264}, std::size_t{300});
  const auto [site_x, center_x] =
      GENERATE(std::pair{0.75, 0.00025}, std::pair{0.25, 0.99975},
               std::pair{0.999, 0.4995});
  CAPTURE(n, site_x, center_x);
  const std::vector<MercatorPoint> points(n, mercator(site_x, 0.5));
  const PointIndex index = PointIndex::build(std::span{points});
  const MercatorPoint center = mercator(center_x, 0.5);
  const MercatorDistance d = core::distance_in_mercator(center, points[0]);
  CHECK(index.nearest_in_mercator(center, d) ==
        Neighbor{.index = 0, .distance = d});
  const auto within = mov::test::indexed_within(index, points, center, d);
  REQUIRE(within.has_value());
  CHECK(within.value_or(std::vector<std::uint32_t>{}).size() == n);
  check_queries(index, points, center, d);
}

TEST_CASE("PointIndex: the empty index finds nothing", "[core][point_index]") {
  const PointIndex index = PointIndex::build(std::span<const Location>{});
  CHECK(index.empty());
  CHECK(not index.nearest_in_mercator(mercator(0.5, 0.5), world_widths(10.0)));
  const MercatorBox world =
      MercatorBox::make({.west = 0.0, .width = 1.0, .north = 0.0, .south = 1.0})
          .value();
  CHECK(mov::test::indexed_in(index, world).empty());
}

TEST_CASE("PointIndex: one point", "[core][point_index]") {
  const std::array points{at(29.0, -90.0)};
  const PointIndex index = PointIndex::build(points);
  REQUIRE(index.size() == 1);
  const MercatorPoint p = core::to_mercator(points[0]);
  SECTION("found at its own position") {
    CHECK(index.nearest_in_mercator(p, world_widths(0.0)) ==
          Neighbor{.index = 0, .distance = world_widths(0.0)});
  }
  SECTION("found only within the radius") {
    const MercatorPoint beside = mercator(p.x() + 0.001, p.y());
    CHECK(index.nearest_in_mercator(beside, world_widths(0.0009)) ==
          std::nullopt);
    const auto found = index.nearest_in_mercator(beside, world_widths(0.0011));
    CHECK(index_of(found) == std::optional<std::uint32_t>{0});
  }
}

TEST_CASE("PointIndex: neighbors across the antimeridian",
          "[core][point_index][antimeridian]") {
  // Aleutian and Fiji-side positions either side of 180.
  const std::array points{at(51.0, 179.9), at(51.0, -179.8), at(51.0, 170.0),
                          at(-17.0, 179.99)};
  const PointIndex index = PointIndex::build(points);
  const auto mercator_points = projected(points);

  const MercatorPoint on_180 = core::to_mercator(at(51.0, 180.0));
  REQUIRE(on_180.x() == 0.0);

  SECTION("nearest looks across") {
    // From -179.85, the point at -179.8 is 0.05 degrees east and the one at
    // 179.9 is 0.25 degrees west, across the antimeridian.
    const MercatorPoint query = core::to_mercator(at(51.0, -179.85));
    const auto nearest = index.nearest_in_mercator(query, world_widths(0.01));
    CHECK(index_of(nearest) == std::optional<std::uint32_t>{1});
    // From 180 itself: 0.1 degrees west, against 0.2 east.
    const auto from_180 = index.nearest_in_mercator(on_180, world_widths(0.01));
    CHECK(index_of(from_180) == std::optional<std::uint32_t>{0});
  }
  SECTION("within reaches both sides") {
    // Within half a degree of 180 on the 51st parallel: not 170.
    const MercatorDistance half_degree = world_widths(0.5 / 360.0);
    CHECK(mov::test::indexed_within(index, mercator_points, on_180,
                                    half_degree) ==
          std::vector<std::uint32_t>{0, 1});
  }
  SECTION("a box across the antimeridian") {
    // From 179 east to -179 holds the three points near 180.
    const MercatorPoint north_west = core::to_mercator(at(60.0, 179.0));
    const MercatorPoint south_east = core::to_mercator(at(-20.0, -179.0));
    const MercatorBox across = mov::test::box_between(
        north_west.x(), south_east.x(), north_west.y(), south_east.y());
    REQUIRE(across.crosses_antimeridian());
    CHECK(mov::test::indexed_in(index, across) ==
          std::vector<std::uint32_t>{0, 1, 3});
  }
}

TEST_CASE("PointIndex: the poles clamp to the Mercator edges",
          "[core][point_index][poles]") {
  const std::array points{at(90.0, 0.0), at(89.0, 120.0), at(-90.0, -45.0),
                          at(core::mercator_latitude_limit, 0.0),
                          at(-86.0, -45.0)};
  const PointIndex index = PointIndex::build(points);
  const auto mercator_points = projected(points);
  CHECK(mercator_points[0].y() == 0.0);
  CHECK(mercator_points[1].y() == 0.0);
  CHECK(mercator_points[2].y() == 1.0);
  CHECK(mercator_points[4].y() == 1.0);
  // The pole and the latitude limit at the same longitude are one point on
  // the plane; the lower index wins.
  CHECK(mercator_points[0] == mercator_points[3]);
  const auto north =
      index.nearest_in_mercator(mercator(0.5, 0.0), world_widths(0.001));
  CHECK(index_of(north) == std::optional<std::uint32_t>{0});
  CHECK(mov::test::indexed_within(index, mercator_points, mercator(0.375, 1.0),
                                  world_widths(0.0)) ==
        std::vector<std::uint32_t>{2, 4});
  const MercatorBox top = mov::test::box_between(0.0, 0.9999, 0.0, 0.0);
  CHECK(mov::test::indexed_in(index, top) ==
        std::vector<std::uint32_t>{0, 1, 3});
}

TEST_CASE("PointIndex: duplicate positions", "[core][point_index]") {
  // 200 stations at four sites, as a catalog with co-located sensors has.
  std::vector<Location> points;
  points.reserve(200);
  for (int i = 0; i < 200; ++i) {
    points.push_back(i % 4 == 0   ? at(30.0, -88.0)
                     : i % 4 == 1 ? at(30.0, -88.0)
                     : i % 4 == 2 ? at(30.1, -88.0)
                                  : at(29.0, -90.0));
  }
  const PointIndex index = PointIndex::build(points);
  const MercatorPoint site = core::to_mercator(at(30.0, -88.0));
  const auto nearest = index.nearest_in_mercator(site, world_widths(0.01));
  CHECK(nearest == Neighbor{.index = 0, .distance = world_widths(0.0)});
  std::size_t at_site = 0;
  index.for_each_within(site, world_widths(0.0), [&at_site](Neighbor n) {
    CHECK(n.index % 4 < 2);
    CHECK(n.distance == world_widths(0.0));
    ++at_site;
  });
  CHECK(at_site == 100);
}

TEST_CASE("PointIndex: Location and Mercator builds agree",
          "[core][point_index]") {
  SplitMix rng{5};
  std::vector<Location> points;
  points.reserve(3000);
  for (int i = 0; i < 3000; ++i) {
    points.push_back(
        at((rng.unit() * 180.0) - 90.0, (rng.unit() * 360.0) - 180.0));
  }
  CHECK(PointIndex::build(points) ==
        PointIndex::build(std::span<const MercatorPoint>{projected(points)}));
}
