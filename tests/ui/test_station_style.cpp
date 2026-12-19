// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The station layers' style values (src/ui/map/station_style.hpp): css(),
// the circle and glyph expressions over view's radius table, and the type
// filters. The map itself draws them in test_main_window.cpp (label gui).

#include <QColor>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstddef>
#include <utility>

#include "mov/core/provider/station_type.hpp"
#include "mov/ui/map/station_style.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/view_scale.hpp"

namespace {

using mov::ui::StationStyle;

[[nodiscard]] QString compact(const QJsonArray& array) {
  return QString::fromUtf8(QJsonDocument{array}.toJson(QJsonDocument::Compact));
}

[[nodiscard]] QString compact(const QJsonObject& object) {
  return QString::fromUtf8(
      QJsonDocument{object}.toJson(QJsonDocument::Compact));
}

const QStringList every_type{
    QStringLiteral("water_level"), QStringLiteral("met"),
    QStringLiteral("air_gap"),     QStringLiteral("predictions"),
    QStringLiteral("stream"),      QStringLiteral("buoy"),
    QStringLiteral("fixed")};

}  // namespace

TEST_CASE("css writes a color as MapLibre reads it", "[station-style]") {
  CHECK(mov::ui::css(QColor{0x12, 0xab, 0x34}) == "rgba(18, 171, 52, 1)");
  CHECK(mov::ui::css(QColor{255, 255, 255, 128}) ==
        "rgba(255, 255, 255, 0.502)");
  CHECK(mov::ui::css(Qt::transparent) == "rgba(0, 0, 0, 0)");
  // An HSL token comes out as its RGB.
  CHECK(mov::ui::css(QColor::fromHslF(0.0F, 1.0F, 0.5F)) ==
        "rgba(255, 0, 0, 1)");
  const StationStyle style;
  CHECK(style.css(QColor{0x12, 0xab, 0x34}) == "rgba(18, 171, 52, 1)");
}

TEST_CASE("a marker's stroke is inside its radius", "[station-style]") {
  using mov::view::MarkerKind;
  // Every kind keeps a circle inside its stroke at every stop (also a
  // static_assert in station_style.hpp).
  for (const MarkerKind kind : mov::view::every_marker_kind) {
    for (const auto& stop : mov::view::radius_stops(kind)) {
      CHECK(stop.radius.value() -
                mov::ui::marker_stroke_width(kind, stop.zoom) >
            0);
    }
  }
  const auto zoom = [](double value) {
    return *mov::view::StyleZoom::make(value);
  };
  // Thin while markers are dots; the mockup's 2 px from where the glyph
  // shows.
  CHECK(mov::ui::marker_stroke_width(MarkerKind::gauge, zoom(4.0)) == 1.0);
  CHECK(mov::ui::marker_stroke_width(MarkerKind::gauge, zoom(9.0)) == 2.0);
  CHECK(mov::ui::marker_stroke_width(MarkerKind::prediction, zoom(0.0)) == 1.5);
  CHECK(mov::ui::marker_stroke_width(MarkerKind::prediction, zoom(16.0)) ==
        2.0);

  // circle-radius excludes the stroke, so radius + stroke is view's
  // radius, the one picking uses (mov/view/pick.hpp).
  const QJsonArray radius =
      mov::ui::circle_radius_expression(MarkerKind::gauge);
  const QJsonArray stroke =
      mov::ui::circle_stroke_width_expression(MarkerKind::gauge);
  const auto stops = mov::view::radius_stops(MarkerKind::gauge);
  REQUIRE(std::cmp_equal(radius.size(), 3 + 2 * stops.size()));
  CHECK(radius.at(0).toString() == "interpolate");
  CHECK(compact(radius.at(2).toArray()) == R"(["zoom"])");
  qsizetype at = 3;  // the first stop's zoom; its value follows
  for (const auto& stop : stops) {
    CHECK(radius.at(at).toDouble() == stop.zoom.value());
    CHECK(radius.at(at + 1).toDouble() + stroke.at(at + 1).toDouble() ==
          Catch::Approx(stop.radius.value()));
    at += 2;
  }
}

TEST_CASE("types_of reads type tokens and ignores the rest",
          "[station-style]") {
  using mov::core::StationType;
  using mov::core::TypeSet;
  CHECK(mov::ui::types_of({}) == TypeSet{});
  CHECK(mov::ui::types_of({QStringLiteral("stream"), QStringLiteral("buoy"),
                           QStringLiteral("no-such-type")}) ==
        (TypeSet{StationType::usgs_stream} | TypeSet{StationType::ndbc_buoy}));
  const TypeSet all = mov::ui::types_of(every_type);
  for (const StationType type : mov::core::every_station_type) {
    CHECK(all.contains(type));
  }
}

TEST_CASE("a layer's filter matches its shown types", "[station-style]") {
  using mov::ui::types_of;
  using mov::view::CatalogLayer;
  CHECK(compact(mov::ui::layer_filter(CatalogLayer::coops_gauges,
                                      types_of(every_type))) ==
        R"(["any",["==",["get","water_level"],true],["==",["get","met"],true],)"
        R"(["==",["get","air_gap"],true]])");
  // Types of other layers do not enter it.
  CHECK(compact(mov::ui::layer_filter(
            CatalogLayer::ndbc,
            types_of({QStringLiteral("fixed"), QStringLiteral("stream")}))) ==
        R"(["any",["==",["get","fixed"],true]])");
  // None shown: a filter that matches nothing, and the layer is hidden.
  CHECK(compact(mov::ui::layer_filter(
            CatalogLayer::usgs, types_of({QStringLiteral("water_level")}))) ==
        R"(["any"])");
  CHECK_FALSE(mov::ui::layer_visible(CatalogLayer::usgs,
                                     types_of({QStringLiteral("met")})));
  CHECK(mov::ui::layer_visible(CatalogLayer::usgs,
                               types_of({QStringLiteral("stream")})));
  CHECK(mov::ui::layer_visible(CatalogLayer::coops_predictions,
                               types_of({QStringLiteral("predictions")})));
}

TEST_CASE("StationStyle gives each layer its expressions for QML",
          "[station-style]") {
  const StationStyle style;
  CHECK(StationStyle::glyphMinZoom() == mov::ui::glyph_min_zoom.value());
  CHECK(StationStyle::glyphPixelSize() == mov::ui::glyph_pixel_size.value());

  SECTION("filter is the layer's, as a variant list") {
    const QVariantList filter =
        style.filter(StationStyle::Layer::Usgs, {QStringLiteral("stream")});
    CHECK(QJsonArray::fromVariantList(filter) ==
          mov::ui::layer_filter(mov::view::CatalogLayer::usgs,
                                mov::ui::types_of({QStringLiteral("stream")})));
  }

  SECTION("a circle layer is hidden when none of its types is shown") {
    const auto layer = GENERATE(
        StationStyle::Layer::CoopsGauges, StationStyle::Layer::Ndbc,
        StationStyle::Layer::Usgs, StationStyle::Layer::CoopsPredictions);
    CHECK(compact(style.circleLayout(layer, every_type)) ==
          R"({"visibility":"visible"})");
    CHECK(compact(style.circleLayout(layer, {})) == R"({"visibility":"none"})");
  }

  SECTION("a gauge is filled; a prediction is a ring of the fill color") {
    const QColor fill{0x12, 0xab, 0x34};
    const QColor stroke{Qt::white};
    const QJsonObject gauge =
        style.circlePaint(StationStyle::Layer::Ndbc, fill, stroke);
    CHECK(gauge["circle-color"].toString() == "rgba(18, 171, 52, 1)");
    CHECK(gauge["circle-stroke-color"].toString() == "rgba(255, 255, 255, 1)");
    CHECK(gauge["circle-radius"].toArray() ==
          mov::ui::circle_radius_expression(mov::view::MarkerKind::gauge));
    // Not current (USGS "active": false): faded.
    CHECK(compact(gauge["circle-opacity"].toArray()) ==
          R"(["case",["==",["get","active"],false],0.45,1])");
    CHECK(gauge["circle-stroke-opacity"] == gauge["circle-opacity"]);

    const QJsonObject ring =
        style.circlePaint(StationStyle::Layer::CoopsPredictions, fill, stroke);
    CHECK(ring["circle-color"].toString() == "rgba(0, 0, 0, 0)");
    CHECK(ring["circle-stroke-color"].toString() == "rgba(18, 171, 52, 1)");
    CHECK(ring["circle-radius"].toArray() ==
          mov::ui::circle_radius_expression(mov::view::MarkerKind::prediction));
  }

  SECTION("the style ids are style_ids'") {
    using mov::view::CatalogLayer;
    CHECK(style.layerId(StationStyle::Layer::CoopsGauges) == "coops-gauges");
    CHECK(style.glyphLayerId(StationStyle::Layer::CoopsGauges) ==
          "coops-gauges-glyph");
    CHECK(style.sourceId(StationStyle::Layer::CoopsPredictions) == "coops");
    CHECK(style.layerId(StationStyle::Layer::CoopsPredictions) ==
          "coops-predictions");
    CHECK(style.glyphLayerId(StationStyle::Layer::CoopsPredictions).isEmpty());
    CHECK(style.glyphName(StationStyle::Layer::CoopsPredictions).isEmpty());
    const auto layer = GENERATE(
        StationStyle::Layer::CoopsGauges, StationStyle::Layer::Ndbc,
        StationStyle::Layer::Usgs, StationStyle::Layer::CoopsPredictions);
    const auto ids = mov::ui::style_ids(mov::ui::to_catalog_layer(layer));
    CHECK(style.layerId(layer).toStdString() == ids.circle);
    CHECK(style.glyphLayerId(layer).toStdString() == ids.glyph);
    CHECK(style.sourceId(layer).toStdString() == ids.source);
    CHECK(style.glyphName(layer).toStdString() == ids.glyph_name);
  }

  SECTION("each gauge layer has its glyph; predictions have none") {
    CHECK(style.glyphImage(StationStyle::Layer::CoopsGauges) == "glyph-coops");
    CHECK(style.glyphImage(StationStyle::Layer::Ndbc) == "glyph-ndbc");
    CHECK(style.glyphImage(StationStyle::Layer::Usgs) == "glyph-usgs");
    CHECK(style.glyphImage(StationStyle::Layer::CoopsPredictions).isEmpty());
  }

  SECTION("a glyph is shown at 1 / ratio of its sprite") {
    const double ratio = GENERATE(1.0, 2.0);
    const QJsonObject layout = style.glyphLayout(
        StationStyle::Layer::Usgs, {QStringLiteral("stream")}, ratio);
    CHECK(layout["icon-image"].toString() == "glyph-usgs");
    const QJsonArray size = layout["icon-size"].toArray();
    REQUIRE(size.size() == 7);
    CHECK(size.at(3).toDouble() == mov::ui::glyph_min_zoom.value());
    CHECK(size.at(5).toDouble() == mov::ui::glyph_full_size_zoom.value());
    CHECK(size.at(4).toDouble() ==
          Catch::Approx(mov::ui::glyph_min_pixel_size.value() /
                        mov::ui::glyph_pixel_size.value() / ratio));
    CHECK(size.at(6).toDouble() == Catch::Approx(1.0 / ratio));
    CHECK(layout["icon-allow-overlap"].toBool());
    CHECK(layout["icon-ignore-placement"].toBool());
    CHECK(layout["visibility"].toString() == "visible");
    CHECK(style.glyphLayout(StationStyle::Layer::Usgs, {}, ratio)["visibility"]
              .toString() == "none");
  }

  SECTION("a ratio that is not positive counts as 1") {
    CHECK(style.glyphLayout(StationStyle::Layer::Ndbc, every_type, 0.0) ==
          style.glyphLayout(StationStyle::Layer::Ndbc, every_type, 1.0));
  }

  SECTION("the glyph fades with its marker") {
    CHECK(compact(style.glyphPaint()) ==
          R"({"icon-opacity":["case",["==",["get","active"],false],0.45,1]})");
  }
}

TEST_CASE("StationStyle's layers are view's catalog layers",
          "[station-style]") {
  using mov::view::CatalogLayer;
  CHECK(mov::ui::to_catalog_layer(StationStyle::Layer::CoopsGauges) ==
        CatalogLayer::coops_gauges);
  CHECK(mov::ui::to_catalog_layer(StationStyle::Layer::Ndbc) ==
        CatalogLayer::ndbc);
  CHECK(mov::ui::to_catalog_layer(StationStyle::Layer::Usgs) ==
        CatalogLayer::usgs);
  CHECK(mov::ui::to_catalog_layer(StationStyle::Layer::CoopsPredictions) ==
        CatalogLayer::coops_predictions);
}

TEST_CASE("a ring sits outside the largest marker", "[station-style]") {
  using mov::ui::Ring;
  using mov::view::MarkerKind;
  // At every gauge stop the ring starts ring_gap beyond the marker; a
  // prediction marker is never larger than a gauge's, so it fits too.
  const QJsonArray radius = mov::ui::ring_radius_expression();
  const auto stops = mov::view::radius_stops(MarkerKind::gauge);
  REQUIRE(std::cmp_equal(radius.size(), 3 + 2 * stops.size()));
  qsizetype at = 3;
  for (const auto& stop : stops) {
    CHECK(radius.at(at).toDouble() == stop.zoom.value());
    CHECK(radius.at(at + 1).toDouble() ==
          stop.radius.value() + mov::ui::ring_gap.value());
    CHECK(mov::view::marker_radius(MarkerKind::prediction, stop.zoom) <=
          stop.radius);
    at += 2;
  }
  CHECK(mov::ui::ring_width(Ring::selection) >
        mov::ui::ring_width(Ring::hover));
  // Qt Location's zoom level is the style zoom plus one.
  CHECK(StationStyle::glyphMinZoomLevel() ==
        mov::ui::glyph_min_zoom.value() + 1.0);

  const StationStyle style;
  CHECK(mov::ui::to_ring(StationStyle::RingLayer::HoverRing) == Ring::hover);
  CHECK(mov::ui::to_ring(StationStyle::RingLayer::SelectionRing) ==
        Ring::selection);
  CHECK(style.ringLayerId(StationStyle::RingLayer::HoverRing) == "hover-ring");
  CHECK(style.ringSourceId(StationStyle::RingLayer::HoverRing) == "hover");
  CHECK(style.ringLayerId(StationStyle::RingLayer::SelectionRing) ==
        "selection-ring");
  CHECK(style.ringSourceId(StationStyle::RingLayer::SelectionRing) ==
        "selection");
  const QJsonObject paint = style.ringPaint(
      StationStyle::RingLayer::SelectionRing, QColor{0x1f, 0x6f, 0xeb});
  CHECK(compact(paint["circle-radius"].toArray()) == compact(radius));
  CHECK(paint["circle-color"] == "rgba(0, 0, 0, 0)");
  CHECK(paint["circle-stroke-width"] == 3.0);
  CHECK(paint["circle-stroke-color"] == "rgba(31, 111, 235, 1)");
  CHECK(style.ringPaint(StationStyle::RingLayer::HoverRing,
                        Qt::black)["circle-stroke-width"] == 2.0);
}
