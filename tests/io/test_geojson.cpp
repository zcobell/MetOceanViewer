// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The GeoJSON writer (mov/io/geojson.hpp): property names and schemas, its
// golden file, and its output parsed back with nlohmann/json (tests may
// include it; src may not outside src/io/json/), as an ordered_json so the
// order of the properties is checked too.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <fstream>
#include <initializer_list>
#include <ios>
#include <limits>
#include <nlohmann/json.hpp>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/io/geojson.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/scratch_dir.hpp"

namespace core = mov::core;
namespace io = mov::io;

using io::PointFeature;
using io::PropertyName;
using io::PropertyNameError;
using io::PropertySchema;
using io::PropertySchemaError;
using io::PropertyValues;
using io::ValueOutsideSchema;
using Json = nlohmann::ordered_json;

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

PropertySchema schema(std::initializer_list<std::string_view> texts) {
  std::vector<PropertyName> names;
  for (const std::string_view t : texts) {
    names.push_back(name(t));
  }
  auto made = PropertySchema::make(names);
  REQUIRE(made.has_value());
  return *std::move(made);
}

std::string format(const PropertySchema& s,
                   std::span<const PointFeature> features) {
  auto text = io::format_point_features(s, features);
  REQUIRE(text.has_value());
  return *std::move(text);
}

/// The parsed document; fails the test unless it is a FeatureCollection.
Json parse(const std::string& text) {
  Json doc = Json::parse(text, nullptr, false);
  REQUIRE(not doc.is_discarded());
  REQUIRE(doc.is_object());
  REQUIRE(doc.size() == 2);
  REQUIRE(doc["type"] == "FeatureCollection");
  REQUIRE(doc["features"].is_array());
  return doc;
}

/// Feature `f` of a document against `feature`: a Point at its longitude
/// and latitude, exactly, and its present values in schema order.
void check_feature(const Json& f, const PropertySchema& s,
                   const PointFeature& feature) {
  REQUIRE(f.is_object());
  CHECK(f.size() == 3);
  CHECK(f["type"] == "Feature");
  const Json& geometry = f["geometry"];
  CHECK(geometry.size() == 2);
  CHECK(geometry["type"] == "Point");
  const Json& xy = geometry["coordinates"];
  REQUIRE(xy.is_array());
  REQUIRE(xy.size() == 2);
  REQUIRE(xy[0].is_number());
  REQUIRE(xy[1].is_number());
  // Exact: the shortest text reads back as the same double (-0 == 0).
  CHECK(xy[0].get<double>() == feature.location.lon());
  CHECK(xy[1].get<double>() == feature.location.lat());
  const Json& properties = f["properties"];
  REQUIRE(properties.is_object());
  auto written = properties.items().begin();
  for (std::size_t c = 0; c < s.names().size(); ++c) {
    const std::optional<bool> value = feature.values.at(c);
    if (not value) {
      CHECK_FALSE(properties.contains(std::string{s.names()[c].view()}));
      continue;
    }
    REQUIRE(written != properties.items().end());
    CHECK(written.key() == s.names()[c].view());  // in schema order
    CHECK(written.value() == *value);
    ++written;
  }
  CHECK(written == properties.items().end());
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
  // A station-type token: network '.' name (decision 116).
  CHECK(PropertyName::make("noaa_coops.water_level")->view() ==
        "noaa_coops.water_level");
  CHECK(PropertyName::make(std::string(PropertyName::max_length, 'x'))
            .has_value());
  CHECK(PropertyName::make("") == std::unexpected{PropertyNameError::empty});
  CHECK(PropertyName::make(std::string(PropertyName::max_length + 1, 'x')) ==
        std::unexpected{PropertyNameError::too_long});
  for (const std::string_view bad :
       {"Met", "_met", "2met", ".met", "met-type", "met type", "m\"et", "m\\et",
        "m\xC3\xA9t"}) {
    CAPTURE(bad);
    CHECK(PropertyName::make(bad) ==
          std::unexpected{PropertyNameError::invalid_character});
  }
}

TEST_CASE("a schema names each property once", "[io][geojson]") {
  const PropertySchema s = schema({"water_level", "met", "active"});
  CHECK(s.names().size() == 3);
  CHECK(s.column(name("met")) == 1);
  CHECK_FALSE(s.column(name("stream")).has_value());
  CHECK(s == schema({"water_level", "met", "active"}));
  CHECK_FALSE(s == schema({"met", "water_level", "active"}));
  const PropertySchema none = schema({});
  CHECK(none.names().empty());
  // A name twice is refused, not deduplicated.
  const std::array twice{name("met"), name("active"), name("met")};
  CHECK(PropertySchema::make(twice) ==
        std::unexpected{PropertySchemaError::duplicate});
  // At most max_properties.
  std::vector<PropertyName> many;
  for (std::size_t i = 0; i <= PropertySchema::max_properties; ++i) {
    many.push_back(name("p" + std::to_string(i)));
  }
  CHECK(PropertySchema::make(
            std::span{many}.first(PropertySchema::max_properties))
            .has_value());
  CHECK(PropertySchema::make(many) ==
        std::unexpected{PropertySchemaError::too_many});
}

TEST_CASE("points are written as their golden GeoJSON", "[io][geojson]") {
  const PropertySchema s = schema({"water_level", "met", "stream", "active"});
  const std::array features{
      PointFeature{.location = at(30.4044, -87.2112),
                   .values = {true, true, std::nullopt, std::nullopt}},
      PointFeature{.location = at(29.58, -96.417222),
                   .values = {std::nullopt, std::nullopt, true, false}},
      // No properties; the antimeridian (-180 is normalized to 180).
      PointFeature{.location = at(-14.28, -180.0), .values = {}},
      // A whole number and negative zero, written as 0; the pole.
      PointFeature{.location = at(90.0, -0.0), .values = {}},
      PointFeature{.location = at(-0.0, 1.5), .values = {}},
  };
  const std::string text = format(s, features);
  check_golden(text, "points.geojson");

  const Json doc = parse(text);
  REQUIRE(doc["features"].size() == features.size());
  for (std::size_t i = 0; i < features.size(); ++i) {
    CAPTURE(i);
    check_feature(doc["features"][i], s, features[i]);
  }
}

TEST_CASE("no points are an empty collection", "[io][geojson]") {
  const std::string text = format(schema({"active"}), {});
  CHECK(text == R"({"type":"FeatureCollection","features":[]})");
  CHECK(parse(text)["features"].empty());
}

TEST_CASE("a value past the schema is refused", "[io][geojson]") {
  const PropertySchema s = schema({"met", "active"});
  PropertyValues outside{};
  outside.at(3) = false;
  const std::array features{
      PointFeature{.location = at(1.0, 2.0), .values = {true, false}},
      PointFeature{.location = at(1.0, 2.0), .values = outside},
      PointFeature{.location = at(1.0, 2.0), .values = {true, true, true}}};
  CHECK(io::format_point_features(s, features) ==
        std::unexpected{ValueOutsideSchema{.feature = 1, .column = 3}});
  CHECK(io::format_point_features(s, std::span{features}.first(1)).has_value());
  CHECK(io::format_point_features(schema({}), std::span{features}.first(1)) ==
        std::unexpected{ValueOutsideSchema{.feature = 0, .column = 0}});
}

TEST_CASE("feature lists join into one collection, in order", "[io][geojson]") {
  const PropertySchema first = schema({"layer_1"});
  const PropertySchema second = schema({"layer_2"});
  const std::array a{
      PointFeature{.location = at(30.0, -87.0), .values = {true}},
      PointFeature{.location = at(31.0, -88.0), .values = {true}}};
  const std::array b{
      PointFeature{.location = at(40.0, -74.0), .values = {true}}};
  const std::string list_a = io::format_point_feature_list(first, a).value();
  const std::string list_b = io::format_point_feature_list(second, b).value();
  const std::string none = io::format_point_feature_list(first, {}).value();
  CHECK(none.empty());
  // A list is a collection's features: format_point_features frames it.
  CHECK(io::join_feature_lists(std::array<std::string_view, 1>{list_a}) ==
        io::format_point_features(first, a).value());
  // Empty lists add nothing, not an empty element.
  const std::string joined = io::join_feature_lists(
      std::array<std::string_view, 4>{none, list_a, none, list_b});
  CHECK(joined == R"({"type":"FeatureCollection","features":[)" + list_a + "," +
                      list_b + "]}");
  const auto features = parse(joined)["features"];
  REQUIRE(features.size() == 3);
  CHECK(features[2]["properties"]["layer_2"] == true);
  CHECK(io::join_feature_lists(std::span<const std::string_view>{}) ==
        R"({"type":"FeatureCollection","features":[]})");
  CHECK(io::format_point_feature_list(schema({}), a) ==
        std::unexpected{ValueOutsideSchema{.feature = 0, .column = 0}});
}

TEST_CASE("random points read back exactly, in input order", "[io][geojson]") {
  // Seeded: the same points on every run and every standard library
  // (mt19937_64's output is specified; the distributions are not, so the
  // doubles are built from its bits).
  std::mt19937_64 bits{20261215};  // NOLINT(cert-msc51-cpp)
  const auto unit = [&bits] {
    return static_cast<double>(bits() >> 11) * 0x1.0p-53;  // [0, 1)
  };
  const PropertySchema s =
      schema({"water_level", "met", "air_gap", "predictions", "active"});
  constexpr std::size_t count = 2'000;
  std::vector<PointFeature> features;
  features.reserve(count + 4);
  for (std::size_t i = 0; i < count; ++i) {
    PointFeature f{
        .location = at((unit() * 180.0) - 90.0, (unit() * 360.0) - 180.0),
        .values = {}};
    const std::uint64_t mask = bits();
    for (std::size_t c = 0; c < s.names().size(); ++c) {
      if (((mask >> c) & 1U) != 0) {
        f.values.at(c) = ((mask >> (c + 8)) & 1U) != 0;
      }
    }
    features.push_back(f);
  }
  // Extremes of the double: the smallest subnormal, the extremes of the
  // range, a value with all 17 significant digits.
  for (const core::Location& extreme :
       {at(std::numeric_limits<double>::denorm_min(),
           -std::numeric_limits<double>::denorm_min()),
        at(-90.0, 180.0), at(89.99999999999999, -179.99999999999997),
        at(0.1 + 0.2, 1e-300)}) {
    features.push_back({.location = extreme, .values = {true}});
  }
  const Json doc = parse(format(s, features));
  REQUIRE(doc["features"].size() == features.size());
  for (std::size_t i = 0; i < features.size(); ++i) {
    CAPTURE(i);
    check_feature(doc["features"][i], s, features[i]);
  }
}
