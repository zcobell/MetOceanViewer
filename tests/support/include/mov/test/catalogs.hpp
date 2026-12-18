// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What the station catalog tests of view and app share: a catalog file's
// text, the Gulf coast's four CO-OPS stations, and boxes in degrees.
// Header-only; the test links io (through view or app).

#include <catch2/catch_test_macros.hpp>
#include <string>
#include <string_view>

#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"

namespace mov::test {

/// A catalog file's text: `stations` (JSON objects, comma-separated) of
/// `provider`, generated at `generated` (YYYY-MM-DDThh:mm:ssZ).
[[nodiscard]] inline std::string catalog_text(std::string_view provider,
                                              std::string_view generated,
                                              std::string_view stations) {
  return std::string{
             R"({"format":"metoceanviewer-stations","version":"1.0","provider":")"} +
         std::string{provider} + R"(","generated":")" + std::string{generated} +
         R"(","sources":[],"stations":[)" + std::string{stations} + "]}";
}

/// The same, generated 2026-10-15T12:00:00Z.
[[nodiscard]] inline std::string catalog_text(std::string_view provider,
                                              std::string_view stations) {
  return catalog_text(provider, "2026-10-15T12:00:00Z", stations);
}

/// Four CO-OPS stations: Pensacola (water level, met), Dauphin Island
/// (water level) and Panama City (predictions) on the Gulf coast, and an
/// air gap station in New York.
inline constexpr std::string_view four_coops_stations =
    R"({"id":"8729840","name":"Pensacola","lon":-87.2112,"lat":30.4044,"coops":{"observed":["six_minute"],"met":["wind"]}},
{"id":"8735180","name":"Dauphin Island","lon":-88.075,"lat":30.25,"coops":{"observed":["six_minute"]}},
{"id":"8517986","name":"Air gap","lon":-74.044831,"lat":40.606224,"coops":{"air_gap":true}},
{"id":"8729108","name":"Panama City","lon":-85.6669,"lat":30.1523,"coops":{"predictions":"any_interval"}})";

/// The Mercator box of its parts; REQUIREs that they make one.
[[nodiscard]] inline core::MercatorBox box(double west, double width,
                                           double north, double south) {
  const auto b = core::MercatorBox::make(
      {.west = west, .width = width, .north = north, .south = south});
  REQUIRE(b.has_value());
  return *b;
}

/// The box of the degrees given: west and east longitude, north and south
/// latitude (east may be less than west: across the antimeridian).
[[nodiscard]] inline core::MercatorBox degrees(double west, double east,
                                               double north, double south) {
  const auto at = [](double lat, double lon) {
    const auto l = core::Location::make({.lat = lat, .lon = lon});
    REQUIRE(l.has_value());
    return core::to_mercator(*l);
  };
  const core::MercatorPoint nw = at(north, west);
  const core::MercatorPoint se = at(south, east);
  const double width =
      se.x() >= nw.x() ? se.x() - nw.x() : se.x() - nw.x() + 1.0;
  return box(nw.x(), width, nw.y(), se.y());
}

}  // namespace mov::test
