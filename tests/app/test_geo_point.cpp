// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <QMetaProperty>
#include <QMetaType>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <string_view>

#include "mov/app/geo_point.hpp"

using mov::app::GeoPoint;

// QML writes a geoPoint as ({lat: ..., lon: ...}) and reads it by these
// property names (QML_STRUCTURED_VALUE in src/ui/qml_types/app_types.hpp).
TEST_CASE("GeoPoint's properties are lat and lon", "[app][geo_point]") {
  const QMetaObject& meta = GeoPoint::staticMetaObject;
  REQUIRE(meta.propertyCount() == 2);
  const QMetaProperty lat = meta.property(meta.indexOfProperty("lat"));
  const QMetaProperty lon = meta.property(meta.indexOfProperty("lon"));
  REQUIRE(lat.isValid());
  REQUIRE(lon.isValid());

  GeoPoint point{.lat = 29.5, .lon = -89.25};
  CHECK(lat.readOnGadget(&point).toDouble() == 29.5);
  CHECK(lon.readOnGadget(&point).toDouble() == -89.25);
  REQUIRE(lat.writeOnGadget(&point, QVariant{30.0}));
  REQUIRE(lon.writeOnGadget(&point, QVariant{-90.0}));
  CHECK(point == GeoPoint{.lat = 30.0, .lon = -90.0});
}

TEST_CASE("A GeoPoint crosses a QVariant as itself", "[app][geo_point]") {
  const GeoPoint point{.lat = -12.0, .lon = 170.5};
  const QVariant variant = QVariant::fromValue(point);
  CHECK(variant.metaType() == QMetaType::fromType<GeoPoint>());
  CHECK(variant.value<GeoPoint>() == point);
  CHECK(std::string_view{QMetaType::fromType<GeoPoint>().name()} ==
        "mov::app::GeoPoint");
  // A default GeoPoint is what QML makes before it assigns the fields.
  CHECK(GeoPoint{} == GeoPoint{.lat = 0.0, .lon = 0.0});
}
