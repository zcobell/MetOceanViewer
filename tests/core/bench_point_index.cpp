// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// PointIndex against a brute-force scan at catalog sizes (docs/gui-design.md
// section 5.3): 17,000 (the CO-OPS and NDBC layers), 40,000 (USGS) and
// 150,000 points. Hidden ([.]); run it on a Release build with
//   mov_core_geometry_tests "[benchmark]"
//
// The points are stations of a coastal catalog: 80 % in clusters along a
// band the size of the US Gulf and Atlantic coasts, 20 % anywhere on the
// map. Each query batch is 1,000 queries:
// - pick: nearest within 8 px at style zoom 4 and 12 (the click tolerance);
// - view: the points in a 1600 x 1000 px view at zoom 5 and 10 (the in-view
//   counts), counted.

#include <array>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/point_index.hpp"
#include "point_index_helpers.hpp"

namespace core = mov::core;
using core::MercatorBox;
using core::MercatorDistance;
using core::MercatorPoint;
using core::PointIndex;
using mov::test::SplitMix;

namespace {

constexpr std::size_t queries = 1000;

std::vector<core::Location> catalog_like(std::uint64_t seed, std::size_t n) {
  SplitMix rng{seed};
  std::vector<core::Location> sites;
  sites.reserve(400);
  for (int i = 0; i < 400; ++i) {
    sites.push_back(core::Location::make({.lat = 24.0 + (rng.unit() * 22.0),
                                          .lon = -98.0 + (rng.unit() * 30.0)})
                        .value());
  }
  std::vector<core::Location> out;
  out.reserve(n);
  for (std::size_t i = 0; i < n; ++i) {
    if (rng.unit() < 0.8) {
      const core::Location& site = sites[rng.next() % sites.size()];
      out.push_back(
          core::Location::make({.lat = site.lat() + ((rng.unit() - 0.5) * 0.6),
                                .lon = site.lon() + ((rng.unit() - 0.5) * 0.6)})
              .value());
    } else {
      out.push_back(core::Location::make({.lat = (rng.unit() * 160.0) - 80.0,
                                          .lon = (rng.unit() * 360.0) - 180.0})
                        .value());
    }
  }
  return out;
}

std::vector<MercatorPoint> projected(std::span<const core::Location> points) {
  std::vector<MercatorPoint> out;
  out.reserve(points.size());
  for (const core::Location& p : points) {
    out.push_back(core::to_mercator(p));
  }
  return out;
}

// Query centers: half at stations, half anywhere in the catalog's band.
std::vector<MercatorPoint> query_centers(std::span<const MercatorPoint> points,
                                         std::uint64_t seed) {
  SplitMix rng{seed};
  std::vector<MercatorPoint> out;
  out.reserve(queries);
  const MercatorPoint sw = core::to_mercator(
      core::Location::make({.lat = 24.0, .lon = -98.0}).value());
  const MercatorPoint ne = core::to_mercator(
      core::Location::make({.lat = 46.0, .lon = -68.0}).value());
  for (std::size_t i = 0; i < queries; ++i) {
    if (i % 2 == 0) {
      out.push_back(points[rng.next() % points.size()]);
    } else {
      out.push_back(
          mov::test::mercator(sw.x() + (rng.unit() * (ne.x() - sw.x())),
                              ne.y() + (rng.unit() * (sw.y() - ne.y()))));
    }
  }
  return out;
}

// pixels / (512 * 2^zoom) world widths.
double world_widths_of(double pixels, int zoom) {
  return pixels / (512.0 * static_cast<double>(std::uint64_t{1} << zoom));
}

std::vector<MercatorBox> views(std::span<const MercatorPoint> centers,
                               int zoom) {
  const double half_w = world_widths_of(1600.0, zoom) / 2.0;
  const double half_h = world_widths_of(1000.0, zoom) / 2.0;
  std::vector<MercatorBox> out;
  out.reserve(centers.size());
  const auto clamp = [](double v) {
    return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v);
  };
  for (const MercatorPoint& c : centers) {
    double west = c.x() - half_w;
    double east = c.x() + half_w;
    west = west < 0.0 ? west + 1.0 : west;
    east = east >= 1.0 ? east - 1.0 : east;
    out.push_back(
        MercatorBox::make(mov::test::mercator(west, clamp(c.y() - half_h)),
                          mov::test::mercator(east, clamp(c.y() + half_h)))
            .value());
  }
  return out;
}

void bench_size(std::size_t n) {
  const auto locations = catalog_like(n, n);
  const auto points = projected(locations);
  const PointIndex index = PointIndex::build(locations);
  const auto centers = query_centers(points, n + 1);
  const std::string size = std::to_string(n);
  // Both sides answer the same question.
  const MercatorDistance pick =
      MercatorDistance::make(world_widths_of(8.0, 6)).value();
  for (const MercatorPoint& c : centers) {
    REQUIRE(index.nearest_in_mercator(c, pick) ==
            mov::test::brute_nearest(points, c, pick));
  }

  BENCHMARK("build from Locations, n = " + size) {
    return PointIndex::build(locations);
  };
  BENCHMARK("build from Mercator points, n = " + size) {
    return PointIndex::build(std::span<const MercatorPoint>{points});
  };

  for (const int zoom : {4, 12}) {
    const MercatorDistance tolerance =
        MercatorDistance::make(world_widths_of(8.0, zoom)).value();
    const std::string label =
        "1000 picks (8 px, zoom " + std::to_string(zoom) + "), n = " + size;
    BENCHMARK("index: " + label) {
      std::size_t found = 0;
      for (const MercatorPoint& c : centers) {
        found += index.nearest_in_mercator(c, tolerance).has_value() ? 1U : 0U;
      }
      return found;
    };
    BENCHMARK("brute force: " + label) {
      std::size_t found = 0;
      for (const MercatorPoint& c : centers) {
        found += mov::test::brute_nearest(points, c, tolerance).has_value()
                     ? 1U
                     : 0U;
      }
      return found;
    };
  }

  for (const int zoom : {5, 10}) {
    const auto boxes = views(centers, zoom);
    const std::string label = "1000 view counts (1600 x 1000 px, zoom " +
                              std::to_string(zoom) + "), n = " + size;
    BENCHMARK("index: " + label) {
      std::size_t count = 0;
      for (const MercatorBox& b : boxes) {
        index.for_each_in(b, [&count](std::uint32_t) { ++count; });
      }
      return count;
    };
    BENCHMARK("brute force: " + label) {
      std::size_t count = 0;
      for (const MercatorBox& b : boxes) {
        for (const MercatorPoint& p : points) {
          count += b.contains(p) ? 1U : 0U;
        }
      }
      return count;
    };
  }
}

}  // namespace

TEST_CASE("PointIndex against brute force, 17,000 points",
          "[.][benchmark][point_index]") {
  bench_size(17'000);
}

TEST_CASE("PointIndex against brute force, 40,000 points",
          "[.][benchmark][point_index]") {
  bench_size(40'000);
}

TEST_CASE("PointIndex against brute force, 150,000 points",
          "[.][benchmark][point_index]") {
  bench_size(150'000);
}
