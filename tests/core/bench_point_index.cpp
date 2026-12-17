// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// PointIndex against a brute-force scan at catalog sizes (docs/gui-design.md
// section 5.3): 17,000 (the CO-OPS and NDBC layers), 40,000 (USGS) and
// 150,000 points. Hidden ([.]); docs/gui-design.md section 5.3 gives the
// command line the table there was measured with.
//
// The points are stations of a coastal catalog: 80 % in clusters along a
// band the size of the US Gulf and Atlantic coasts, 20 % anywhere on the
// map. Each query batch is 1,000 queries over the same centers, warm in the
// cache after the first sample:
// - pick: nearest within 8 px at style zoom 4 and 12 (the click tolerance);
// - view: the points in a 1600 x 1000 px view at zoom 5 and 10 (the in-view
//   counts), counted.
// Half the centers are near a station, 1 to 6 px from it as a click is, and
// half anywhere in the band. Every query is checked against the brute force
// before anything is timed.

#include <algorithm>
#include <array>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/point_index.hpp"
#include "mov/core/to_vector.hpp"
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

// The world widths a pixel spans at style zoom `zoom`: 1 / (512 * 2^zoom),
// as a view Delta x / widthPx gives it.
double world_widths_per_pixel(int zoom) {
  return std::ldexp(1.0 / 512.0, -zoom);
}

// Query centers: half 1 to 6 px from a station in a random direction, half
// anywhere in the catalog's band.
std::vector<MercatorPoint> query_centers(std::span<const MercatorPoint> points,
                                         std::uint64_t seed, int zoom) {
  SplitMix rng{seed};
  const MercatorPoint sw = core::to_mercator(
      core::Location::make({.lat = 24.0, .lon = -98.0}).value());
  const MercatorPoint ne = core::to_mercator(
      core::Location::make({.lat = 46.0, .lon = -68.0}).value());
  const auto center = [&](std::size_t i) {
    if (i % 2 == 1) {
      return mov::test::mercator(sw.x() + (rng.unit() * (ne.x() - sw.x())),
                                 ne.y() + (rng.unit() * (sw.y() - ne.y())));
    }
    const MercatorPoint station = points[rng.next() % points.size()];
    const double offset =
        (1.0 + (5.0 * rng.unit())) * world_widths_per_pixel(zoom);
    const double angle = 2.0 * std::numbers::pi * rng.unit();
    const double x = station.x() + (offset * std::cos(angle));
    return mov::test::mercator(
        x - std::floor(x),
        std::clamp(station.y() + (offset * std::sin(angle)), 0.0, 1.0));
  };
  return core::to_vector(std::views::iota(std::size_t{0}, queries) |
                         std::views::transform(center));
}

// 1600 x 1000 px views at `zoom`, one around each center.
std::vector<MercatorBox> views(std::span<const MercatorPoint> centers,
                               int zoom) {
  const double scale = world_widths_per_pixel(zoom);
  return core::to_vector(
      centers | std::views::transform([scale](MercatorPoint c) {
        return MercatorBox::of_view({.center_x = c.x(),
                                     .center_y = c.y(),
                                     .width = 1600.0 * scale,
                                     .height = 1000.0 * scale})
            .value();
      }));
}

void bench_size(std::size_t n) {
  const auto locations = catalog_like(n, n);
  const auto points = mov::test::projected(locations);
  const PointIndex index = PointIndex::build(locations);
  const std::string size = std::to_string(n);

  BENCHMARK("build from Locations, n = " + size) {
    return PointIndex::build(locations);
  };
  BENCHMARK("build from Mercator points, n = " + size) {
    return PointIndex::build(std::span<const MercatorPoint>{points});
  };

  for (const int zoom : {4, 12}) {
    const auto centers = query_centers(points, n + 1, zoom);
    const MercatorDistance tolerance =
        MercatorDistance::in_world_widths(8.0 * world_widths_per_pixel(zoom))
            .value();
    // Both sides answer the same question.
    for (const MercatorPoint& c : centers) {
      REQUIRE(index.nearest_in_mercator(c, tolerance) ==
              mov::test::brute_nearest(points, c, tolerance));
    }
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
    const auto boxes = views(query_centers(points, n + 2, zoom), zoom);
    for (const MercatorBox& b : boxes) {
      REQUIRE(mov::test::indexed_in(index, b) ==
              mov::test::brute_in(points, b));
    }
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
