// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// nearest_on_ground against core::distance over all points, with the points
// and the centers where Mercator is worst: beside the poles, past the
// latitude limit and across the antimeridian.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/great_circle.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/nearest_on_ground.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
#include "point_index_helpers.hpp"
#include "test_helpers.hpp"

namespace core = mov::core;
using core::GroundNeighbor;
using core::Length;
using core::LengthUnit;
using core::Location;
using core::MercatorBox;
using core::PointIndex;
using mov::test::must;
using mov::test::SplitMix;

namespace {

Location at(double lat, double lon) {
  return Location::make({.lat = lat, .lon = lon}).value();
}

Length meters(double v) { return Length::in(v, LengthUnit::meter); }

std::optional<GroundNeighbor> search(const PointIndex& index,
                                     std::span<const Location> points,
                                     Location center, Length radius) {
  return nearest_on_ground(index, center, radius,
                           [points](std::uint32_t i) { return points[i]; });
}

// Every point, by its distance: what nearest_on_ground must equal, bit for
// bit.
template <class Accept>
std::optional<GroundNeighbor> scan(std::span<const Location> points,
                                   Location center, Length radius,
                                   Accept accept) {
  std::optional<GroundNeighbor> best;
  for (std::uint32_t i = 0; i < points.size(); ++i) {
    const Length d = distance(center, points[i]);
    if (d <= radius and accept(i) and (not best or d < best->distance)) {
      best = GroundNeighbor{.index = i, .distance = d};
    }
  }
  return best;
}

struct Region {
  double lat;     // the middle
  double lon;     // the middle; may pass 180
  double spread;  // degrees either way
};

Location somewhere(const Region& r, SplitMix& rng) {
  const double lat = r.lat + (((2.0 * rng.unit()) - 1.0) * r.spread);
  const double lon = r.lon + (((2.0 * rng.unit()) - 1.0) * r.spread);
  return at(std::clamp(lat, -90.0, 90.0), lon);
}

}  // namespace

TEST_CASE("nearest_on_ground equals a scan by core::distance",
          "[core][nearest_on_ground]") {
  const Region region = GENERATE(
      Region{.lat = 0.0, .lon = 90.0, .spread = 90.0},  // half the world
      Region{.lat = 29.5, .lon = -89.5, .spread = 0.02},
      Region{.lat = 52.0, .lon = 180.0, .spread = 0.05},  // Aleutians
      Region{.lat = -17.0, .lon = 180.0, .spread = 3.0},
      Region{.lat = 85.05, .lon = 180.0, .spread = 0.3},  // Mercator's limit
      Region{.lat = 90.0, .lon = 90.0, .spread = 90.0},
      Region{.lat = 89.9, .lon = 90.0, .spread = 0.1},
      Region{.lat = -90.0, .lon = 90.0, .spread = 5.0});
  CAPTURE(region.lat, region.lon, region.spread);
  SplitMix rng{20261228};
  std::vector<Location> points(700, at(0.0, 0.0));
  std::ranges::generate(points, [&] { return somewhere(region, rng); });
  const PointIndex index = PointIndex::build(points);
  const auto every_third = [](std::uint32_t i) { return i % 3 == 1; };
  for (int q = 0; q < 60; ++q) {
    // Some of the centers are points: a distance of 0.
    const Location center = q % 5 == 0 ? points[rng.next() % points.size()]
                                       : somewhere(region, rng);
    CAPTURE(center.lat(), center.lon());
    // A limit exactly at the distance of a point is inclusive.
    const Length to_a_point =
        distance(center, points[rng.next() % points.size()]);
    for (const Length radius :
         {meters(0.0), meters(100.0), meters(5e3), meters(3e5), meters(9e6),
          meters(3e7), to_a_point}) {
      CAPTURE(radius.as(LengthUnit::meter));
      CHECK(search(index, points, center, radius) ==
            scan(points, center, radius, [](std::uint32_t) { return true; }));
      CHECK(nearest_on_ground(
                index, center, radius,
                [&points](std::uint32_t i) { return points[i]; },
                every_third) == scan(points, center, radius, every_third));
    }
  }
}

TEST_CASE("nearest_on_ground finds what the plane has farther away",
          "[core][nearest_on_ground]") {
  // At 60 degrees a degree of longitude is half as long as one of latitude,
  // and on the plane one of latitude is twice one of longitude.
  const std::array points{at(60.0, 10.9), at(60.4, 10.0)};
  const PointIndex index = PointIndex::build(points);
  const auto found = search(index, points, at(60.0, 10.0), meters(1e5));
  CHECK(must(found).index == 1);
}

TEST_CASE("nearest_on_ground over the pole", "[core][nearest_on_ground]") {
  // 0.02 degrees apart across the pole, half a world apart on the plane; the
  // other one is beside the center on the plane.
  const std::array points{at(89.0, 0.0), at(89.99, 180.0)};
  const PointIndex index = PointIndex::build(points);
  CHECK(must(search(index, points, at(89.99, 0.0), meters(5e3))).index == 1);
}

TEST_CASE("nearest_on_ground: of equally near points the lowest index",
          "[core][nearest_on_ground]") {
  const std::vector<Location> points(200, at(29.0, -90.0));
  const PointIndex index = PointIndex::build(points);
  CHECK(search(index, points, at(29.0, -90.0), meters(100.0)) ==
        GroundNeighbor{.index = 0, .distance = Length{}});
  CHECK(must(nearest_on_ground(
                 index, at(29.0, -90.0), meters(100.0),
                 [&points](std::uint32_t i) { return points[i]; },
                 [](std::uint32_t i) { return i >= 70; }))
            .index == 70);
}

TEST_CASE("nearest_on_ground: no points, no radius",
          "[core][nearest_on_ground]") {
  const std::vector<Location> none;
  CHECK(not search(PointIndex{}, none, at(0.0, 0.0), meters(1e7)));
  const std::array points{at(29.0, -90.0)};
  const PointIndex index = PointIndex::build(points);
  CHECK(not search(index, points, points[0], meters(-1.0)));
  CHECK(not search(index, points, points[0], meters(mov::test::quiet_nan)));
  CHECK(
      must(search(index, points, at(-29.0, 90.0), meters(mov::test::infinity)))
          .index == 0);
}

TEST_CASE("ground_box is the world's width once it reaches a pole",
          "[core][nearest_on_ground]") {
  const auto box = [](Location center, double radius_m) {
    return must(ground_box(center, meters(radius_m)));
  };
  // A degree of latitude is 111.2 km.
  CHECK(not box(at(89.0, 20.0), 100e3).spans_world());
  CHECK(box(at(89.0, 20.0), 112e3).spans_world());
  CHECK(box(at(-89.0, 20.0), 112e3).spans_world());
  const MercatorBox small = box(at(0.0, 180.0), 111.2e3);
  CHECK(small.crosses_antimeridian());
  CHECK(small.width() > 2.0 / 360.0);
  CHECK(small.width() < 2.03 / 360.0);
  CHECK(not ground_box(at(0.0, 0.0), meters(-1.0)));
}
