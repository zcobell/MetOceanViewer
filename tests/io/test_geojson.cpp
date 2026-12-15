// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The GeoJSON writer (mov/io/geojson.hpp): its golden file, and its output
// parsed back with nlohmann/json (tests may include it; src may not outside
// src/io/json/).

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <fstream>
#include <ios>
#include <limits>
#include <nlohmann/json.hpp>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/io/geojson.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/scratch_dir.hpp"

namespace core = mov::core;
namespace io = mov::io;

using io::BoolProperty;
using io::PointFeature;
using io::PropertyName;
using io::PropertyNameError;

namespace {

core::Location at(double lat, double lon) {
  const auto location = core::Location::make({.lat = lat, .lon = lon});
  REQUIRE(location.has_value());
  return *location;
}

PropertyName name(std::string_view text) {
  const auto n = PropertyName::make(text);
  REQUIRE(n.has_value());
  return *n;
}

BoolProperty flag(std::string_view text, bool value) {
  return {.name = name(text), .value = value};
}

/// The parsed document; fails the test unless it is a FeatureCollection.
nlohmann::json parse(const std::string& text) {
  nlohmann::json doc = nlohmann::json::parse(text, nullptr, false);
  REQUIRE_FALSE(doc.is_discarded());
  REQUIRE(doc.is_object());
  REQUIRE(doc.size() == 2);
  REQUIRE(doc["type"] == "FeatureCollection");
  REQUIRE(doc["features"].is_array());
  return doc;
}

/// Feature `f` of `doc` against `expected`: a Point at its longitude and
/// latitude, exactly, and the properties `want` in order.
void check_feature(const nlohmann::json& f, const core::Location& location,
                   std::span<const BoolProperty> want) {
  REQUIRE(f.is_object());
  CHECK(f.size() == 3);
  CHECK(f["type"] == "Feature");
  const nlohmann::json& geometry = f["geometry"];
  CHECK(geometry.size() == 2);
  CHECK(geometry["type"] == "Point");
  const nlohmann::json& xy = geometry["coordinates"];
  REQUIRE(xy.is_array());
  REQUIRE(xy.size() == 2);
  REQUIRE(xy[0].is_number());
  REQUIRE(xy[1].is_number());
  // Exact: the shortest text reads back as the same double (-0 as 0: a
  // reader takes "-0" for the integer 0).
  CHECK(xy[0].get<double>() == location.lon());
  CHECK(xy[1].get<double>() == location.lat());
  const nlohmann::json& properties = f["properties"];
  REQUIRE(properties.is_object());
  REQUIRE(properties.size() == want.size());
  for (const BoolProperty& p : want) {
    const std::string key{p.name.view()};
    REQUIRE(properties.contains(key));
    CHECK(properties[key] == p.value);
  }
}

void check_golden(const std::string& actual, std::string_view file) {
  const std::string expected = mov::test::read_bytes(
      mov::test::fixture("io/geojson/" + std::string{file}));
  if (actual != expected) {
    std::ofstream out{std::string{file} + ".actual", std::ios::binary};
    out << actual;
  }
  CHECK(actual == expected);
}

}  // namespace

TEST_CASE("a property name is a lower-case identifier", "[io][geojson]") {
  CHECK(PropertyName::make("water_level")->view() == "water_level");
  CHECK(PropertyName::make("a")->view() == "a");
  CHECK(PropertyName::make("t2_b_")->view() == "t2_b_");
  CHECK(PropertyName::make(std::string(PropertyName::max_length, 'x'))
            .has_value());
  CHECK(PropertyName::make("") == std::unexpected{PropertyNameError::empty});
  CHECK(PropertyName::make(std::string(PropertyName::max_length + 1, 'x')) ==
        std::unexpected{PropertyNameError::too_long});
  for (const std::string_view bad :
       {"Met", "_met", "2met", "met-type", "met type", "m\"et", "m\\et",
        "m\xC3\xA9t"}) {
    CAPTURE(bad);
    CHECK(PropertyName::make(bad) ==
          std::unexpected{PropertyNameError::invalid_character});
  }
  STATIC_REQUIRE(PropertyName::make("active")->view() == "active");
  STATIC_REQUIRE(*PropertyName::make("met") == *PropertyName::make("met"));
  STATIC_REQUIRE(*PropertyName::make("met") != *PropertyName::make("me"));
}

TEST_CASE("points are written as their golden GeoJSON", "[io][geojson]") {
  const std::array gauge{flag("water_level", true), flag("met", true)};
  const std::array ended{flag("stream", true), flag("active", false)};
  const std::array features{
      PointFeature{.location = at(30.4044, -87.2112), .properties = gauge},
      PointFeature{.location = at(29.58, -96.417222), .properties = ended},
      // No properties; the antimeridian (-180 is normalized to 180).
      PointFeature{.location = at(-14.28, -180.0), .properties = {}},
      // A whole number and negative zero; the pole.
      PointFeature{.location = at(90.0, -0.0), .properties = {}},
  };
  const std::string text = io::format_point_features(features);
  check_golden(text, "points.geojson");

  const nlohmann::json doc = parse(text);
  REQUIRE(doc["features"].size() == features.size());
  for (std::size_t i = 0; i < features.size(); ++i) {
    CAPTURE(i);
    check_feature(doc["features"][i], features[i].location,
                  features[i].properties);
  }
}

TEST_CASE("no points are an empty collection", "[io][geojson]") {
  const std::string text = io::format_point_features({});
  CHECK(text == R"({"type":"FeatureCollection","features":[]})");
  CHECK(parse(text)["features"].empty());
}

TEST_CASE("of two properties with one name the first is written",
          "[io][geojson]") {
  const std::array twice{flag("met", true), flag("active", false),
                         flag("met", false), flag("active", true)};
  const std::array features{
      PointFeature{.location = at(1.0, 2.0), .properties = twice}};
  const std::string text = io::format_point_features(features);
  CHECK(text.find(R"("properties":{"met":true,"active":false}})") !=
        std::string::npos);
  check_feature(parse(text)["features"][0], features[0].location,
                std::span{twice}.first(2));
}

TEST_CASE("random points read back exactly, in input order", "[io][geojson]") {
  // Seeded: the same points on every run and every standard library
  // (mt19937_64's output is specified; the distributions are not, so the
  // doubles are built from its bits).
  std::mt19937_64 bits{20261215};  // NOLINT(cert-msc51-cpp)
  const auto unit = [&bits] {
    return static_cast<double>(bits() >> 11) * 0x1.0p-53;  // [0, 1)
  };
  const std::array names{name("water_level"), name("met"), name("air_gap"),
                         name("predictions"), name("active")};
  constexpr std::size_t count = 2'000;
  std::vector<core::Location> locations;
  std::vector<std::vector<BoolProperty>> properties(count);
  locations.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    locations.push_back(at((unit() * 180.0) - 90.0, (unit() * 360.0) - 180.0));
    const std::uint64_t mask = bits();
    for (std::size_t k = 0; k < names.size(); ++k) {
      if (((mask >> k) & 1U) != 0) {
        properties[i].push_back(
            {.name = names[k], .value = ((mask >> (k + 8)) & 1U) != 0});
      }
    }
  }
  // Extremes of the double: the smallest subnormal, the extremes of the
  // range, a value with all 17 significant digits.
  const std::array extremes{at(std::numeric_limits<double>::denorm_min(),
                               -std::numeric_limits<double>::denorm_min()),
                            at(-90.0, 180.0),
                            at(89.99999999999999, -179.99999999999997),
                            at(0.1 + 0.2, 1e-300)};
  locations.insert(locations.end(), extremes.begin(), extremes.end());
  properties.resize(locations.size());

  std::vector<PointFeature> features;
  features.reserve(locations.size());
  for (std::size_t i = 0; i < locations.size(); ++i) {
    features.push_back({.location = locations[i], .properties = properties[i]});
  }
  const nlohmann::json doc = parse(io::format_point_features(features));
  REQUIRE(doc["features"].size() == features.size());
  for (std::size_t i = 0; i < features.size(); ++i) {
    CAPTURE(i);
    check_feature(doc["features"][i], locations[i], properties[i]);
  }
}
