// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Web Mercator projection (round trip and fixed points), and great-circle
// distance and initial bearing against tables computed independently: the
// central angle as atan2(|a x b|, a . b) on unit vectors, and the bearing as
// the direction of b in a's local east-north frame (Python, double precision).

#include <algorithm>
#include <array>
#include <bit>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>

#include "mov/core/detail/numeric.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/great_circle.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/units.hpp"
#include "point_index_helpers.hpp"

namespace core = mov::core;
using core::LengthUnit;
using core::Location;
using core::MercatorPoint;
using mov::test::SplitMix;

namespace {

Location at(double lat, double lon) {
  return Location::make({.lat = lat, .lon = lon}).value();
}

double meters(core::Length d) { return d.as(LengthUnit::meter); }

// The bearing in degrees, or -1 (no bearing is negative) when there is none.
double degrees(std::optional<core::Bearing> b) {
  return b.transform(&core::Bearing::degrees).value_or(-1.0);
}

struct DistanceRow {
  core::LatLon a{};
  core::LatLon b{};
  double meters{};
  std::optional<double> bearing{};
};

Location at(core::LatLon p) { return at(p.lat, p.lon); }

}  // namespace

TEST_CASE("to_mercator: fixed points", "[core][geometry][mercator]") {
  CHECK(core::to_mercator(at(0.0, 0.0)) == mov::test::mercator(0.5, 0.5));
  CHECK(core::to_mercator(at(0.0, -90.0)).x() == 0.25);
  CHECK(core::to_mercator(at(0.0, 90.0)).x() == 0.75);
  // 180 and -180 are one meridian, at x = 0.
  CHECK(core::to_mercator(at(10.0, 180.0)).x() == 0.0);
  CHECK(core::to_mercator(at(10.0, -180.0)).x() == 0.0);
  CHECK(core::to_mercator(at(10.0, -179.999)).x() > 0.0);
  CHECK(core::to_mercator(at(10.0, 179.999)).x() < 1.0);
  // The latitude limit and beyond are the edges, exactly.
  CHECK(core::to_mercator(at(core::mercator_latitude_limit, 0.0)).y() == 0.0);
  CHECK(core::to_mercator(at(90.0, 0.0)).y() == 0.0);
  CHECK(core::to_mercator(at(-core::mercator_latitude_limit, 0.0)).y() == 1.0);
  CHECK(core::to_mercator(at(-90.0, 0.0)).y() == 1.0);
  // Just inside the limit, y is inside the plane.
  const double y_inside = core::to_mercator(at(85.05, 0.0)).y();
  CHECK(y_inside > 0.0);
  CHECK(y_inside < 1e-4);
  // North is up: y grows southward, symmetric about the equator.
  const double y_north = core::to_mercator(at(45.0, 0.0)).y();
  const double y_south = core::to_mercator(at(-45.0, 0.0)).y();
  CHECK(y_north < 0.5);
  CHECK(y_north + y_south == Catch::Approx(1.0).epsilon(1e-15));
  // 45 degrees: ln(tan(67.5 degrees)) = asinh(1).
  CHECK(y_north ==
        Catch::Approx(0.5 - (std::asinh(1.0) / (2.0 * std::numbers::pi)))
            .epsilon(1e-15));
}

TEST_CASE("from_mercator: fixed points", "[core][geometry][mercator]") {
  CHECK(core::from_mercator(mov::test::mercator(0.5, 0.5)) == at(0.0, 0.0));
  // x = 0 is -180, which Location keeps as 180.
  CHECK(core::from_mercator(mov::test::mercator(0.0, 0.5)).lon() == 180.0);
  CHECK(core::from_mercator(mov::test::mercator(0.25, 0.0)).lat() ==
        Catch::Approx(core::mercator_latitude_limit).epsilon(1e-15));
  CHECK(core::from_mercator(mov::test::mercator(0.25, 1.0)).lat() ==
        Catch::Approx(-core::mercator_latitude_limit).epsilon(1e-15));
}

TEST_CASE("Mercator round trips", "[core][geometry][mercator]") {
  SplitMix rng{2026};
  for (int i = 0; i < 10000; ++i) {
    const double lat =
        ((rng.unit() * 2.0) - 1.0) * core::mercator_latitude_limit;
    const double lon = (rng.unit() * 360.0) - 180.0;
    const Location p = at(lat, lon);
    const Location back = core::from_mercator(core::to_mercator(p));
    CAPTURE(lat, lon, back.lat(), back.lon());
    CHECK(std::abs(back.lat() - p.lat()) < 1e-9);
    // Longitudes compared the short way round (-180 comes back as 180).
    const double dlon = std::abs(back.lon() - p.lon());
    CHECK(std::min(dlon, 360.0 - dlon) < 1e-9);

    const MercatorPoint m = mov::test::mercator(rng.unit(), rng.unit());
    const MercatorPoint m_back = core::to_mercator(core::from_mercator(m));
    CAPTURE(m.x(), m.y(), m_back.x(), m_back.y());
    CHECK(mov::test::squared_distance(m, m_back) < 1e-24);
  }
}

TEST_CASE("distance and initial_bearing: reference table",
          "[core][geometry][great_circle]") {
  const std::array rows{
      // One degree of the equator: R * pi / 180.
      DistanceRow{.a = {.lat = 0.0, .lon = 0.0},
                  .b = {.lat = 0.0, .lon = 1.0},
                  .meters = 111195.0802335329,
                  .bearing = 90.0},
      DistanceRow{.a = {.lat = 0.0, .lon = 0.0},
                  .b = {.lat = 90.0, .lon = 0.0},
                  .meters = 10007557.221017962,
                  .bearing = 0.0},
      // Across the antimeridian: one degree, not 359.
      DistanceRow{.a = {.lat = 0.0, .lon = 179.5},
                  .b = {.lat = 0.0, .lon = -179.5},
                  .meters = 111195.08023353321,
                  .bearing = 90.0},
      DistanceRow{.a = {.lat = 60.0, .lon = -179.9},
                  .b = {.lat = 60.0, .lon = 179.9},
                  .meters = 11119.503789357772,
                  .bearing = 270.0866025623631},
      // Pensacola to Dauphin Island (CO-OPS 8729840, 8735180).
      DistanceRow{.a = {.lat = 30.4044, .lon = -87.2112},
                  .b = {.lat = 30.25, .lon = -88.075},
                  .meters = 84665.14591440329,
                  .bearing = 258.5186816223611},
      // The default pairing tolerance (decision 71), due north.
      DistanceRow{.a = {.lat = 29.0, .lon = -90.0},
                  .b = {.lat = 29.000899321605917, .lon = -90.0},
                  .meters = 100.00013812519296,
                  .bearing = 0.0},
      DistanceRow{.a = {.lat = 40.7128, .lon = -74.0060},
                  .b = {.lat = 51.5074, .lon = -0.1278},
                  .meters = 5570229.873656523,
                  .bearing = 51.212616824197184},
      DistanceRow{.a = {.lat = -33.8688, .lon = 151.2093},
                  .b = {.lat = -36.8485, .lon = 174.7633},
                  .meters = 2155901.303831338,
                  .bearing = 105.57565358519378},
      // From the south pole every way is north: no bearing.
      DistanceRow{.a = {.lat = -90.0, .lon = 0.0},
                  .b = {.lat = 0.0, .lon = 0.0},
                  .meters = 10007557.221017962,
                  .bearing = std::nullopt},
      // To a pole there is one: due north.
      DistanceRow{.a = {.lat = 0.0, .lon = 0.0},
                  .b = {.lat = 90.0, .lon = 45.0},
                  .meters = 10007557.221017962,
                  .bearing = 0.0},
      // The same point, and the same pole at two longitudes.
      DistanceRow{.a = {.lat = 29.0, .lon = -90.0},
                  .b = {.lat = 29.0, .lon = -90.0},
                  .meters = 0.0,
                  .bearing = std::nullopt},
      DistanceRow{.a = {.lat = 90.0, .lon = 10.0},
                  .b = {.lat = 90.0, .lon = -120.0},
                  .meters = 0.0,
                  .bearing = std::nullopt},
  };
  for (const DistanceRow& row : rows) {
    CAPTURE(row.a.lat, row.a.lon, row.b.lat, row.b.lon);
    const Location a = at(row.a);
    const Location b = at(row.b);
    CHECK(meters(core::distance(a, b)) ==
          Catch::Approx(row.meters).epsilon(1e-12).margin(1e-6));
    CHECK(meters(core::distance(b, a)) ==
          Catch::Approx(row.meters).epsilon(1e-12).margin(1e-6));
    const auto bearing = core::initial_bearing(a, b);
    REQUIRE(bearing.has_value() == row.bearing.has_value());
    if (bearing) {
      CHECK(degrees(bearing) ==
            Catch::Approx(row.bearing.value_or(-2.0)).margin(1e-9));
    }
  }
}

TEST_CASE("distance and initial_bearing: antipodes",
          "[core][geometry][great_circle]") {
  // Half the circumference, and no bearing. The haversine form is
  // ill-conditioned here: a last-bit error in h moves the result by up to a
  // few decimetres, which pairing (metres to kilometres apart) never meets.
  const double half = 20015114.442035925;
  const std::array pairs{std::array{at(0.0, 0.0), at(0.0, 180.0)},
                         std::array{at(90.0, 0.0), at(-90.0, 30.0)},
                         std::array{at(20.0, -100.0), at(-20.0, 80.0)},
                         std::array{at(-45.5, 0.0), at(45.5, 180.0)}};
  for (const auto& [a, b] : pairs) {
    CAPTURE(a.lat(), a.lon(), b.lat(), b.lon());
    CHECK(meters(core::distance(a, b)) == Catch::Approx(half).margin(0.5));
    CHECK(not core::initial_bearing(a, b));
    CHECK(not core::initial_bearing(b, a));
  }
}

TEST_CASE("distance uses the WGS 84 mean radius",
          "[core][geometry][great_circle]") {
  CHECK(meters(core::earth_mean_radius) == 6371008.8);
  // The CLI's --near before decision 71 used 6371 km: a quarter meridian
  // grows by R * pi / 2 * 8.8 m / 6371 km, 13.8 m.
  const double quarter = meters(core::distance(at(0.0, 0.0), at(90.0, 0.0)));
  CHECK(quarter - (6371000.0 * std::numbers::pi / 2.0) ==
        Catch::Approx(8.8 * std::numbers::pi / 2.0).epsilon(1e-9));
}

TEST_CASE("initial_bearing: the compass points and the poles",
          "[core][geometry][great_circle]") {
  SECTION("the four compass points") {
    const Location origin = at(0.0, 0.0);
    CHECK(degrees(core::initial_bearing(origin, at(1.0, 0.0))) == 0.0);
    CHECK(degrees(core::initial_bearing(origin, at(0.0, 1.0))) == 90.0);
    CHECK(degrees(core::initial_bearing(origin, at(-1.0, 0.0))) == 180.0);
    CHECK(degrees(core::initial_bearing(origin, at(0.0, -1.0))) == 270.0);
  }
  SECTION("none from a pole, where every way is south or every way north") {
    CHECK(not core::initial_bearing(at(90.0, 0.0), at(0.0, 30.0)));
    CHECK(not core::initial_bearing(at(90.0, 0.0), at(0.0, -30.0)));
    CHECK(not core::initial_bearing(at(-90.0, 120.0), at(10.0, 0.0)));
    CHECK(not core::initial_bearing(at(90.0, 10.0), at(90.0, -120.0)));
  }
  SECTION("toward a pole: due north or due south") {
    CHECK(degrees(core::initial_bearing(at(10.0, 30.0), at(90.0, 0.0))) ==
          Catch::Approx(0.0).margin(1e-9));
    CHECK(degrees(core::initial_bearing(at(10.0, 30.0), at(-90.0, 0.0))) ==
          Catch::Approx(180.0).margin(1e-9));
  }
  SECTION("due north just west of 0 is 0, not 360") {
    const auto north =
        core::initial_bearing(at(10.0, -1e-13), at(20.0, -1e-13));
    CHECK(degrees(north) >= 0.0);
    CHECK(degrees(north) < 360.0);
  }
}

TEST_CASE("distance is a metric on random points",
          "[core][geometry][great_circle]") {
  SplitMix rng{71};
  const auto random_location = [&rng] {
    return at((rng.unit() * 180.0) - 90.0, (rng.unit() * 360.0) - 180.0);
  };
  for (int i = 0; i < 2000; ++i) {
    const Location a = random_location();
    const Location b = random_location();
    const Location c = random_location();
    CHECK(core::distance(a, a) == core::Length{});
    CHECK(core::distance(a, b) == core::distance(b, a));
    CHECK(meters(core::distance(a, b)) <=
          meters(core::earth_mean_radius) * std::numbers::pi * (1.0 + 1e-15));
    CHECK(meters(core::distance(a, c)) <=
          meters(core::distance(a, b)) + meters(core::distance(b, c)) + 1e-6);
    const auto bearing = core::initial_bearing(a, b);
    CHECK(degrees(bearing) >= 0.0);
    CHECK(degrees(bearing) < 360.0);
  }
}

TEST_CASE("MercatorDistance::of_pixels: an overflowing product",
          "[core][geometry][mercator]") {
  CHECK(core::MercatorDistance::of_pixels(1e300, 1e300).error() ==
        core::MercatorDistanceError::not_finite);
}

TEST_CASE("square_root: correctly rounded, bit for bit std::sqrt",
          "[core][geometry]") {
  using core::detail::correctly_rounded_square_root;
  using core::detail::square_root;
  // What constant evaluation computes, bit for bit what std::sqrt returns.
  const auto agrees = [](double v) {
    return std::bit_cast<std::uint64_t>(correctly_rounded_square_root(v)) ==
           std::bit_cast<std::uint64_t>(std::sqrt(v));
  };
  // CHECKs only a disagreement, so a million agreeing inputs stay cheap,
  // and counts them for the section's own CHECK.
  int disagreements = 0;
  const auto check = [&agrees, &disagreements](double v) {
    if (not agrees(v)) {
      ++disagreements;
      CAPTURE(v, std::sqrt(v), correctly_rounded_square_root(v));
      CHECK(agrees(v));
    }
  };
  SECTION("in constant expressions") {
    constexpr std::array inputs{2.0,    3.0,  0.5,  1e-10,
                                0.0123, 7e-5, 1.75, 0x1.0p-1074};
    constexpr std::array roots{square_root(inputs[0]), square_root(inputs[1]),
                               square_root(inputs[2]), square_root(inputs[3]),
                               square_root(inputs[4]), square_root(inputs[5]),
                               square_root(inputs[6]), square_root(inputs[7])};
    for (std::size_t i = 0; i < inputs.size(); ++i) {
      CAPTURE(inputs[i]);
      CHECK(roots[i] == std::sqrt(inputs[i]));
    }
  }
  SECTION("edges: zeros, subnormals, powers of two, the largest double") {
    for (const double v :
         {0.0, -0.0, 0x1.0p-1074, 0x1.0p-1073, 0x1.ffffffffffffep-1023,
          0x0.fffffffffffffp-1022, 0x1.0p-1022, 0.25, 0.5, 1.0, 2.0, 4.0,
          0x1.fffffffffffffp-1, 0x1.0000000000001p+0,
          std::numeric_limits<double>::max()}) {
      check(v);
    }
    CHECK(disagreements == 0);
  }
  SECTION("squares of doubles and their neighbors") {
    // Roots that are representable, and the inputs an ulp either side of
    // them, where rounding is closest to a tie.
    SplitMix rng{1};
    for (int i = 0; i < 100'000; ++i) {
      const double r = 1.0 + rng.unit();
      const double v = r * r;
      check(v);
      check(std::nextafter(v, 0.0));
      check(std::nextafter(v, 8.0));
    }
    CHECK(disagreements == 0);
  }
  SECTION("random bit patterns") {
    // Every finite positive double is equally likely: all exponents,
    // subnormals included.
    SplitMix rng{20261215};
    int checked = 0;
    while (checked < 1'000'000) {
      const double v = std::bit_cast<double>(rng.next() >> 1U);
      if (not core::detail::is_finite(v)) {
        continue;
      }
      ++checked;
      check(v);
    }
    CHECK(disagreements == 0);
  }
}
