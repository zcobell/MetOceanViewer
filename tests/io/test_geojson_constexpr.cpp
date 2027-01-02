// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// STATIC_REQUIRE checks for the GeoJSON names (mov/io/geojson.hpp): every
// station-type token is a property name, and a schema refuses a name twice.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <expected>
#include <vector>

#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/io/geojson.hpp"

namespace core = mov::core;
namespace io = mov::io;

using io::PropertyName;
using io::PropertySchema;
using io::PropertySchemaError;

TEST_CASE("property names compare by text", "[io][geojson][constexpr]") {
  STATIC_REQUIRE(PropertyName::make("active")->view() == "active");
  STATIC_REQUIRE(*PropertyName::make("met") == *PropertyName::make("met"));
  STATIC_REQUIRE(*PropertyName::make("met") != *PropertyName::make("me"));
}

TEST_CASE("every station-type token is a property name other than active",
          "[io][geojson][constexpr]") {
  // The map's sources name a property per station type, and `active`.
  STATIC_REQUIRE(std::ranges::all_of(
      core::station_type_table, [](const core::StationTypeInfo& row) {
        const auto made = PropertyName::make(row.token);
        return made.has_value() and made->view() == row.token and
               made->view() != "active";
      }));
  // So every type on the map and `active` make one schema.
  STATIC_REQUIRE([] {
    std::vector<PropertyName> names;
    names.reserve(core::app_station_types.size() + 1);
    for (const core::StationType type : core::app_station_types) {
      names.push_back(*PropertyName::make(core::to_token(type)));
    }
    names.push_back(*PropertyName::make("active"));
    const auto schema = PropertySchema::make(names);
    return schema.has_value() and
           schema->names().size() == core::app_station_types.size() + 1;
  }());
}

TEST_CASE("a schema refuses a name twice", "[io][geojson][constexpr]") {
  STATIC_REQUIRE([] {
    const std::array names{*PropertyName::make("met"),
                           *PropertyName::make("active"),
                           *PropertyName::make("met")};
    return PropertySchema::make(names) ==
           std::unexpected{PropertySchemaError::duplicate};
  }());
  STATIC_REQUIRE([] {
    const std::array names{*PropertyName::make("met"),
                           *PropertyName::make("active")};
    const auto schema = PropertySchema::make(names);
    return schema.has_value() and schema->column(names[1]) == 1;
  }());
}
