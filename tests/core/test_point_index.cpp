// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// PointIndex against a brute-force scan on seeded random point sets, and its
// edge cases on real positions: the antimeridian, the poles, duplicates, the
// empty index and a single point.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/point_index.hpp"
#include "point_index_helpers.hpp"

namespace core = mov::core;
using core::Location;
using core::MercatorBox;
using core::MercatorDistance;
using core::MercatorPoint;
using core::Neighbor;
using core::PointIndex;
using mov::test::mercator;
using mov::test::SplitMix;
using mov::test::world_widths;

namespace {

Location at(double lat, double lon) {
  return Location::make({.lat = lat, .lon = lon}).value();
}

std::vector<MercatorPoint> projected(std::span<const Location> points) {
  std::vector<MercatorPoint> out;
  out.reserve(points.size());
  for (const Location& p : points) {
    out.push_back(core::to_mercator(p));
  }
  return out;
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
  const double y0 = rng.unit();
  const double y1 = rng.unit();
  // West and east in either order: half the boxes cross the antimeridian.
  return MercatorBox::make(mercator(x0, y0 < y1 ? y0 : y1),
                           mercator(x1, y0 < y1 ? y1 : y0))
      .value();
}

// Every kind of query at many centers and radii, on the index and by scan.
void check_against_brute_force(std::span<const MercatorPoint> points,
                               std::uint64_t seed) {
  const PointIndex index = PointIndex::build(points);
  REQUIRE(index.size() == points.size());
  SplitMix rng{seed};
  constexpr std::array radii{0.0, 1e-4, 3e-3, 0.02, 0.1, 0.4, 0.75};
  for (int q = 0; q < 40; ++q) {
    // Every fourth center is one of the points, so zero distances occur.
    const MercatorPoint center = (q % 4 == 0 and not points.empty())
                                     ? points[rng.next() % points.size()]
                                     : mercator(rng.unit(), rng.unit());
    for (const double r : radii) {
      const MercatorDistance radius = world_widths(r);
      CAPTURE(q, r, center.x(), center.y());
      CHECK(index.nearest_in_mercator(center, radius) ==
            mov::test::brute_nearest(points, center, radius));
      CHECK(mov::test::indexed_within(index, points, center, radius) ==
            mov::test::brute_within(points, center, radius));
    }
    const MercatorBox b = random_box(rng);
    CAPTURE(q, b.west(), b.east(), b.north(), b.south());
    CHECK(mov::test::indexed_in(index, b) == mov::test::brute_in(points, b));
  }
}

}  // namespace

TEST_CASE("PointIndex matches a brute-force scan on uniform points",
          "[core][point_index]") {
  // Sizes around the leaf size and well past it.
  const std::size_t n =
      GENERATE(std::size_t{0}, std::size_t{1}, std::size_t{2}, std::size_t{63},
               std::size_t{64}, std::size_t{65}, std::size_t{129},
               std::size_t{1000}, std::size_t{20000});
  const std::uint64_t seed =
      GENERATE(std::uint64_t{1}, std::uint64_t{20261215});
  CAPTURE(n, seed);
  const auto points = mov::test::uniform_points(seed, n);
  check_against_brute_force(points, seed * 7);
}

TEST_CASE("PointIndex matches a brute-force scan on duplicates at the edges",
          "[core][point_index]") {
  const std::size_t n = GENERATE(std::size_t{100}, std::size_t{5000});
  const std::uint64_t seed = GENERATE(std::uint64_t{3}, std::uint64_t{71});
  CAPTURE(n, seed);
  const auto points = edge_heavy_points(seed, n);
  check_against_brute_force(points, seed + 11);
}

TEST_CASE("PointIndex: the empty index finds nothing", "[core][point_index]") {
  const PointIndex index = PointIndex::build(std::span<const Location>{});
  CHECK(index.empty());
  CHECK(not index.nearest_in_mercator(mercator(0.5, 0.5), world_widths(10.0)));
  const MercatorBox world =
      MercatorBox::make(mercator(0.0, 0.0), mercator(0.999, 1.0)).value();
  CHECK(mov::test::indexed_in(index, world).empty());
}

TEST_CASE("PointIndex: one point", "[core][point_index]") {
  const std::array points{at(29.0, -90.0)};
  const PointIndex index = PointIndex::build(points);
  REQUIRE(index.size() == 1);
  const MercatorPoint p = core::to_mercator(points[0]);
  CHECK(index.nearest_in_mercator(p, world_widths(0.0)) ==
        Neighbor{.index = 0, .distance = world_widths(0.0)});
  const MercatorPoint beside = mercator(p.x() + 0.001, p.y());
  CHECK(index.nearest_in_mercator(beside, world_widths(0.0009)) ==
        std::nullopt);
  const auto found = index.nearest_in_mercator(beside, world_widths(0.0011));
  CHECK(index_of(found) == std::optional<std::uint32_t>{0});
}

TEST_CASE("PointIndex: neighbors across the antimeridian",
          "[core][point_index][antimeridian]") {
  // Aleutian and Fiji-side positions either side of 180.
  const std::array points{at(51.0, 179.9), at(51.0, -179.8), at(51.0, 170.0),
                          at(-17.0, 179.99)};
  const PointIndex index = PointIndex::build(points);
  const auto mercator_points = projected(points);

  // From -179.85, the point at -179.8 is 0.05 degrees east and the one at
  // 179.9 is 0.25 degrees west, across the antimeridian.
  const MercatorPoint query = core::to_mercator(at(51.0, -179.85));
  const auto nearest = index.nearest_in_mercator(query, world_widths(0.01));
  CHECK(index_of(nearest) == std::optional<std::uint32_t>{1});

  const MercatorPoint on_180 = core::to_mercator(at(51.0, 180.0));
  CHECK(on_180.x() == 0.0);
  const auto from_180 = index.nearest_in_mercator(on_180, world_widths(0.01));
  CHECK(index_of(from_180) ==
        std::optional<std::uint32_t>{0});  // 0.1 degrees west, against 0.2 east

  // Within half a degree of 180 on the 51st parallel: both sides, not 170.
  const MercatorDistance half_degree = world_widths(0.5 / 360.0);
  CHECK(
      mov::test::indexed_within(index, mercator_points, on_180, half_degree) ==
      std::vector<std::uint32_t>{0, 1});

  // A box from 179 east to -179 holds the three points near 180.
  const MercatorBox across =
      MercatorBox::make(core::to_mercator(at(60.0, 179.0)),
                        core::to_mercator(at(-20.0, -179.0)))
          .value();
  REQUIRE(across.crosses_antimeridian());
  CHECK(mov::test::indexed_in(index, across) ==
        std::vector<std::uint32_t>{0, 1, 3});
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
  const MercatorBox top =
      MercatorBox::make(mercator(0.0, 0.0), mercator(0.9999, 0.0)).value();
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
  index.for_each_within(site, world_widths(0.0),
                        [&at_site](std::uint32_t i, MercatorDistance d) {
                          CHECK(i % 4 < 2);
                          CHECK(d == world_widths(0.0));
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
