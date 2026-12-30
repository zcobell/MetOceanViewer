// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The station layers' style values (src/ui/map/station_style.hpp): css(),
// the circle and glyph expressions over view's radius table, and the type
// filters. The map itself draws them in test_main_window.cpp (label gui).

#include <QColor>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <QtCore/QtTypes>
#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <cmath>
#include <cstddef>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

#include "mov/core/hwm.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/test/must.hpp"
#include "mov/ui/map/station_style.hpp"
#include "mov/view/mark_payload.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/parting_box.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/ring_step.hpp"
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

const QStringList every_type{QStringLiteral("noaa_coops.water_level"),
                             QStringLiteral("noaa_coops.met"),
                             QStringLiteral("noaa_coops.air_gap"),
                             QStringLiteral("noaa_coops.predictions"),
                             QStringLiteral("usgs.stream"),
                             QStringLiteral("ndbc.buoy"),
                             QStringLiteral("ndbc.fixed")};

[[nodiscard]] QString text(std::string_view s) {
  return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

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

TEST_CASE("the zoom that parts stations is the flight's closest",
          "[station-style][here]") {
  // StationMap.qml's flyToBox: glyphMinZoomLevel + 3.
  CHECK(mov::view::closest_flight.value() ==
        mov::ui::glyph_min_zoom.value() + 3.0);
}

TEST_CASE("types_of reads type tokens and ignores the rest",
          "[station-style]") {
  using mov::core::StationType;
  using mov::core::TypeSet;
  CHECK(mov::ui::types_of({}) == TypeSet{});
  CHECK(mov::ui::types_of(
            {QStringLiteral("usgs.stream"), QStringLiteral("ndbc.buoy"),
             QStringLiteral("no-such-type"), QStringLiteral("stream")}) ==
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
        R"(["any",["==",["get","noaa_coops.water_level"],true],)"
        R"(["==",["get","noaa_coops.met"],true],)"
        R"(["==",["get","noaa_coops.air_gap"],true]])");
  // Types of other layers do not enter it.
  CHECK(compact(mov::ui::layer_filter(
            CatalogLayer::ndbc, types_of({QStringLiteral("ndbc.fixed"),
                                          QStringLiteral("usgs.stream")}))) ==
        R"(["any",["==",["get","ndbc.fixed"],true]])");
  // None shown: a filter that matches nothing, and the layer is hidden.
  CHECK(compact(mov::ui::layer_filter(
            CatalogLayer::usgs,
            types_of({QStringLiteral("noaa_coops.water_level")}))) ==
        R"(["any"])");
  CHECK_FALSE(mov::ui::layer_visible(
      CatalogLayer::usgs, types_of({QStringLiteral("noaa_coops.met")})));
  CHECK(mov::ui::layer_visible(CatalogLayer::usgs,
                               types_of({QStringLiteral("usgs.stream")})));
  CHECK(mov::ui::layer_visible(
      CatalogLayer::coops_predictions,
      types_of({QStringLiteral("noaa_coops.predictions")})));
}

TEST_CASE("a map layer gives its expressions for QML", "[station-style]") {
  using mov::ui::MapLayer;
  using mov::view::CatalogLayer;
  CHECK(StationStyle::glyphMinZoom() == mov::ui::glyph_min_zoom.value());
  CHECK(StationStyle::glyphPixelSize() == mov::ui::glyph_pixel_size.value());
  const MapLayer usgs{CatalogLayer::usgs};
  const MapLayer ndbc{CatalogLayer::ndbc};
  const MapLayer predictions{CatalogLayer::coops_predictions};

  SECTION("filter is the layer's, as a variant list") {
    const QVariantList filter = usgs.filter({QStringLiteral("usgs.stream")});
    CHECK(QJsonArray::fromVariantList(filter) ==
          mov::ui::layer_filter(
              CatalogLayer::usgs,
              mov::ui::types_of({QStringLiteral("usgs.stream")})));
  }

  SECTION("a circle layer is hidden when none of its types is shown") {
    const auto layer = GENERATE(from_range(mov::view::every_catalog_layer));
    CHECK(compact(MapLayer{layer}.circleLayout(every_type)) ==
          R"({"visibility":"visible"})");
    CHECK(compact(MapLayer{layer}.circleLayout({})) ==
          R"({"visibility":"none"})");
  }

  SECTION("a gauge is filled; a prediction is a ring of the fill color") {
    const QColor fill{0x12, 0xab, 0x34};
    const QColor stroke{Qt::white};
    const QJsonObject gauge = ndbc.circlePaint(fill, stroke, Qt::transparent);
    CHECK(gauge["circle-color"].toString() == "rgba(18, 171, 52, 1)");
    CHECK(gauge["circle-stroke-color"].toString() == "rgba(255, 255, 255, 1)");
    CHECK(gauge["circle-radius"].toArray() ==
          mov::ui::circle_radius_expression(mov::view::MarkerKind::gauge));
    // Not current (USGS "active": false): faded.
    CHECK(compact(gauge["circle-opacity"].toArray()) ==
          R"(["case",["==",["get","active"],false],0.45,1])");
    CHECK(gauge["circle-stroke-opacity"] == gauge["circle-opacity"]);

    const QJsonObject ring =
        predictions.circlePaint(fill, stroke, Qt::transparent);
    CHECK(ring["circle-color"].toString() == "rgba(0, 0, 0, 0)");
    CHECK(ring["circle-stroke-color"].toString() == "rgba(18, 171, 52, 1)");
    CHECK(ring["circle-radius"].toArray() ==
          mov::ui::circle_radius_expression(mov::view::MarkerKind::prediction));
    // Over satellite imagery it has a color inside; a gauge has its fill.
    CHECK(predictions.circlePaint(fill, stroke, stroke)["circle-color"] ==
          "rgba(255, 255, 255, 1)");
    CHECK(ndbc.circlePaint(fill, stroke, stroke) == gauge);
  }

  SECTION("the style ids are style_ids'") {
    const auto layer = GENERATE(from_range(mov::view::every_catalog_layer));
    const auto ids = mov::ui::style_ids(layer);
    const MapLayer row{layer};
    CHECK(row.layerId().toStdString() == ids.circle);
    CHECK(row.hasGlyph() == ids.glyph.has_value());
    CHECK(
        row.glyphLayerId().toStdString() ==
        ids.glyph
            .transform([](const mov::ui::GlyphLayerIds& g) { return g.layer; })
            .value_or(std::string{}));
    CHECK(row.source() == mov::ui::MapSource{mov::view::layer_network(layer)});
    CHECK(row.source().sourceId().toStdString() == ids.source);
  }

  SECTION("a glyph is shown at 1 / ratio of its sprite") {
    const double ratio = GENERATE(1.0, 2.0);
    const QJsonObject layout =
        usgs.glyphLayout({QStringLiteral("usgs.stream")}, ratio);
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
    CHECK(usgs.glyphLayout({}, ratio)["visibility"].toString() == "none");
    CHECK(MapLayer{CatalogLayer::coops_gauges}
              .glyphLayout(every_type, ratio)["icon-image"]
              .toString() == "glyph-noaa_coops");
    // A layer without a glyph is hidden whatever is shown.
    CHECK(predictions.glyphLayout(every_type, ratio)["visibility"] == "none");
  }

  SECTION("a glyph without a sprite yet is hidden") {
    CHECK(ndbc.glyphLayout(every_type, 1.0)["visibility"] == "visible");
    CHECK(ndbc.glyphLayout(every_type, 0.0)["visibility"] == "none");
  }

  SECTION("the glyph fades with its marker") {
    const StationStyle style;
    CHECK(compact(style.glyphPaint()) ==
          R"({"icon-opacity":["case",["==",["get","active"],false],0.45,1]})");
  }

  SECTION("a default one, QML's default value, is no layer") {
    const MapLayer none;
    CHECK(none.layerId().isEmpty());
    CHECK_FALSE(none.hasGlyph());
    CHECK(none.glyphLayerId().isEmpty());
    CHECK(none.source() == mov::ui::MapSource{});
    CHECK(compact(QJsonArray::fromVariantList(none.filter(every_type))) ==
          R"(["any"])");
    CHECK(compact(none.circleLayout(every_type)) == R"({"visibility":"none"})");
    CHECK(none.circlePaint(Qt::red, Qt::white, Qt::white).isEmpty());
    CHECK(none.glyphLayout(every_type, 1.0).isEmpty());
  }
}

TEST_CASE("a map source gives its provider's ids for QML", "[station-style]") {
  const auto network = GENERATE(from_range(mov::view::every_network));
  const mov::ui::MapSource source{network};
  const auto ids = mov::ui::style_ids(network.source());
  CHECK(source.token() == text(mov::core::to_token(network.source())));
  CHECK(source.sourceId().toStdString() == ids.source);
  CHECK(source.hasGlyph() == ids.glyph.has_value());
  CHECK(source.glyphName().toStdString() ==
        ids.glyph.transform([](const mov::ui::GlyphIds& g) { return g.name; })
            .value_or(std::string{}));
  CHECK(source.glyphImage().toStdString() ==
        ids.glyph.transform([](const mov::ui::GlyphIds& g) { return g.image; })
            .value_or(std::string{}));

  const mov::ui::MapSource none;
  CHECK(none.token().isEmpty());
  CHECK(none.sourceId().isEmpty());
  CHECK_FALSE(none.hasGlyph());
  CHECK(none.glyphName().isEmpty());
  CHECK(none.glyphImage().isEmpty());
}

TEST_CASE("the style's catalog parameters come from view's tables",
          "[station-style]") {
  using mov::ui::MapLayer;
  using mov::ui::MapSource;
  using mov::view::CatalogLayer;
  // One source per network, in its order.
  QList<MapSource> sources;
  for (const mov::view::Network network : mov::view::every_network) {
    sources.push_back(MapSource{network});
  }
  CHECK(StationStyle::sources() == sources);
  // Bottom to top: the layer table reversed.
  CHECK(StationStyle::layersBottomUp() ==
        QList<MapLayer>{MapLayer{CatalogLayer::coops_predictions},
                        MapLayer{CatalogLayer::usgs},
                        MapLayer{CatalogLayer::ndbc},
                        MapLayer{CatalogLayer::coops_gauges}});
}

TEST_CASE("a layer's style ids are its provider's and its marker's",
          "[station-style]") {
  using mov::view::CatalogLayer;
  CHECK(mov::ui::style_ids(CatalogLayer::coops_gauges) ==
        mov::ui::LayerStyleIds{
            .circle = "noaa_coops-gauge",
            .source = "noaa_coops",
            .glyph = mov::ui::GlyphLayerIds{.layer = "noaa_coops-gauge-glyph",
                                            .sprite = "noaa_coops"}});
  CHECK(mov::ui::style_ids(CatalogLayer::coops_predictions) ==
        mov::ui::LayerStyleIds{.circle = "noaa_coops-prediction",
                               .source = "noaa_coops",
                               .glyph = std::nullopt});
  CHECK(mov::ui::style_ids(CatalogLayer::usgs) ==
        mov::ui::LayerStyleIds{
            .circle = "usgs-gauge",
            .source = "usgs",
            .glyph = mov::ui::GlyphLayerIds{.layer = "usgs-gauge-glyph",
                                            .sprite = "usgs"}});
  CHECK(mov::ui::style_ids(mov::core::DataSource::ndbc) ==
        mov::ui::SourceStyleIds{
            .source = "ndbc",
            .glyph = mov::ui::GlyphIds{.name = "ndbc", .image = "glyph-ndbc"}});
  // The source a layer draws is the provider pick reads its payload from
  // (map_pointer.cpp): both are the layer's network.
  for (const CatalogLayer layer : mov::view::every_catalog_layer) {
    CHECK(mov::ui::style_ids(layer).source ==
          mov::ui::style_ids(mov::view::layer_network(layer).source()).source);
  }
  STATIC_REQUIRE(mov::ui::has_glyph(mov::core::DataSource::noaa_coops));
  STATIC_REQUIRE_FALSE(mov::ui::has_glyph(mov::core::DataSource::user));
  STATIC_REQUIRE(mov::ui::draws_glyph(CatalogLayer::coops_gauges));
  STATIC_REQUIRE_FALSE(mov::ui::draws_glyph(CatalogLayer::coops_predictions));
}

namespace {

/// What a mark's radius at a zoom stop is about a station that stands alone,
/// or about a gauge: the last of ["match", ["get", "widest_ring"], ...], which
/// is the last of ["case", ["has", "hwm_dry"], ...], a high-water mark's.
[[nodiscard]] QJsonValue otherwise(const QJsonValue& at_stop) {
  const QJsonArray match = at_stop.toArray().last().toArray();
  REQUIRE(match.size() == 7);
  CHECK(match.at(0) == "match");
  CHECK(compact(match.at(1).toArray()) == R"(["get","widest_ring"])");
  return match.last();
}
[[nodiscard]] QJsonArray alone(const QJsonValue& at_stop) {
  return otherwise(at_stop).toArray();
}

}  // namespace

// docs/phase6-design.md §2.2.
TEST_CASE("a mark goes round the outermost ring of a nest",
          "[station-style][nested_rings]") {
  using mov::view::MarkerKind;
  using mov::view::RingStep;
  const QJsonArray radius =
      StationStyle{}.compareHaloPaint(Qt::white)["circle-radius"].toArray();
  qsizetype at = 3;
  for (const auto& stop : mov::view::radius_stops(MarkerKind::gauge)) {
    CAPTURE(stop.zoom.value());
    const QJsonArray match = radius.at(at + 1).toArray().last().toArray();
    for (const int step : {1, 2}) {
      CHECK(match.at(2 * step) == step);
      const auto ring =
          mov::test::must(RingStep::make(static_cast<std::size_t>(step)));
      CHECK(match.at((2 * step) + 1).toDouble() ==
            std::max(stop.radius, mov::view::project_radius(stop.zoom, ring))
                .value());
    }
    at += 2;
  }
}

TEST_CASE("a project station's ring is as wide as its place in the nest says",
          "[station-style][nested_rings]") {
  using mov::view::MarkerKind;
  using mov::view::RingStep;
  const QJsonArray radius = mov::ui::project_radius_expression();
  const QJsonArray strokes =
      mov::ui::circle_stroke_width_expression(MarkerKind::project);
  REQUIRE(radius.size() == strokes.size());
  qsizetype at = 3;
  for (const auto& stop : mov::view::radius_stops(MarkerKind::project)) {
    CAPTURE(stop.zoom.value());
    CHECK(radius.at(at) == strokes.at(at));
    // ["case", ["has", "ring_3"], r3, ["has", "ring_2"], r2, r1].
    const QJsonArray by_ring = radius.at(at + 1).toArray();
    REQUIRE(by_ring.size() == 6);
    CHECK(compact(by_ring.at(1).toArray()) == R"(["has","ring_3"])");
    CHECK(compact(by_ring.at(3).toArray()) == R"(["has","ring_2"])");
    const double stroke = strokes.at(at + 1).toDouble();
    for (const auto& [step, place] :
         {std::pair{std::size_t{2}, 2}, std::pair{std::size_t{1}, 4},
          std::pair{std::size_t{0}, 5}}) {
      CHECK(by_ring.at(place).toDouble() + stroke ==
            Catch::Approx(mov::view::project_radius(
                              stop.zoom, mov::test::must(RingStep::make(step)))
                              .value()));
    }
    at += 2;
  }
}

TEST_CASE("the project layers' colors and filter", "[station-style]") {
  namespace key = mov::view::project_map_layer;
  const StationStyle style;
  const auto name = [](std::string_view text) {
    return QString::fromLatin1(text.data(),
                               static_cast<qsizetype>(text.size()));
  };
  const auto layer = [&](const char* property, bool shown) {
    return QVariant{
        QVariantMap{{name(key::property), QString::fromLatin1(property)},
                    {name(key::shown), shown}}};
  };
  const QVariantList layers{layer("layer_1", true), layer("layer_2", false),
                            layer("layer_3", true)};
  const QJsonObject layout = style.projectLayout(layers);
  CHECK(layout["visibility"] == "visible");
  CHECK(compact(layout["circle-sort-key"].toArray()) ==
        R"(["case",["has","ring_3"],-2,["has","ring_2"],-1,0])");
  CHECK(style.projectLayout({})["visibility"] == "none");
  // The third has no color.
  const QJsonObject paint =
      style.projectPaint(layers, {QColor{Qt::red}, QColor{1, 2, 3}}, Qt::gray);
  CHECK(compact(paint["circle-stroke-color"].toArray()) ==
        R"js(["case",["has","layer_1"],"rgba(255, 0, 0, 1)",)js"
        R"js(["has","layer_2"],"rgba(1, 2, 3, 1)",)js"
        R"js(["has","layer_3"],"rgba(160, 160, 164, 1)",)js"
        R"js("rgba(160, 160, 164, 1)"])js");
  // The rings are filled over imagery only, by the layer under the marks.
  CHECK(paint["circle-color"] == "rgba(0, 0, 0, 0)");
  CHECK(style.projectFillLayout(layers, true) == layout);
  CHECK(style.projectFillLayout(layers, false)["visibility"] == "none");
  CHECK(style.projectFillLayout({}, true)["visibility"] == "none");
  const QJsonObject fill = style.projectFillPaint(Qt::white);
  CHECK(fill["circle-radius"] == paint["circle-radius"]);
  CHECK(fill["circle-color"] == "rgba(255, 255, 255, 1)");
  CHECK(compact(QJsonArray::fromVariantList(style.projectFilter(layers))) ==
        R"(["all",["!",["has","undrawn"]],)"
        R"(["any",["has","layer_1"],["has","layer_3"]]])");
}

namespace {

/// What `category` takes at the stop whose expression is `at_stop`:
/// ["case", ["has", "hwm_dry"], dry's, ["has", "hwm_0"], ..., others'].
[[nodiscard]] QJsonValue of_category(const QJsonValue& at_stop,
                                     mov::core::HwmCategory category) {
  const QJsonArray cases = at_stop.toArray();
  REQUIRE(std::cmp_equal(cases.size(),
                         2 + (2 * mov::core::every_hwm_category.size())));
  CHECK(cases.at(0) == "case");
  const qsizetype at = 1 + (2 * static_cast<qsizetype>(category));
  const std::string name{mov::view::mark_feature::category(category)};
  CHECK(compact(cases.at(at).toArray()).toStdString() ==
        R"(["has",")" + name + R"("])");
  return cases.at(at + 1);
}

/// Ends of the ramp and what is not on it, as MapPalette gives them.
[[nodiscard]] QList<QColor> eight_colors() {
  QList<QColor> colors;
  for (int i = 0; i < 8; ++i) {
    colors.push_back(QColor{10 * i, 0, 0});
  }
  return colors;
}

}  // namespace

// docs/phase6-design.md §4.1.
TEST_CASE("a mark's disc, outline and edge are as wide as pick takes it to be",
          "[station-style][marks]") {
  using mov::core::HwmCategory;
  const StationStyle style;
  const QJsonObject paint =
      style.markPaint(eight_colors(), Qt::gray, Qt::white, Qt::transparent);
  const QJsonArray radius = paint["circle-radius"].toArray();
  const QJsonArray strokes = paint["circle-stroke-width"].toArray();
  const QJsonArray edges =
      style.markEdgePaint(Qt::darkGray)["circle-radius"].toArray();
  for (const HwmCategory category : mov::core::every_hwm_category) {
    CAPTURE(mov::view::mark_feature::category(category));
    qsizetype at = 3;
    for (const auto& stop : mov::view::mark_radius_stops(category)) {
      CAPTURE(stop.zoom.value());
      CHECK(radius.at(at).toDouble() == stop.zoom.value());
      const double drawn = of_category(radius.at(at + 1), category).toDouble() +
                           of_category(strokes.at(at + 1), category).toDouble();
      const double edge = of_category(edges.at(at + 1), category).toDouble();
      if (category == HwmCategory::dry) {
        CHECK(drawn == Catch::Approx(stop.radius.value()));
        CHECK(edge == 0.0);
      } else {
        CHECK(edge == stop.radius.value());
        CHECK(drawn == Catch::Approx(stop.radius.value() -
                                     mov::ui::mark_rim(stop.zoom).edge));
      }
      at += 2;
    }
    CHECK(at == radius.size());
  }
}

TEST_CASE("a mark has its class's color, and a dry one is an empty ring",
          "[station-style][marks]") {
  using mov::core::HwmCategory;
  const StationStyle style;
  const QJsonObject paint =
      style.markPaint(eight_colors(), Qt::gray, Qt::white, Qt::transparent);
  const QJsonValue fill = paint["circle-color"];
  const QJsonValue stroke = paint["circle-stroke-color"];
  CHECK(of_category(fill, HwmCategory::dry) == "rgba(0, 0, 0, 0)");
  CHECK(of_category(stroke, HwmCategory::dry) == mov::ui::css(Qt::gray));
  for (const HwmCategory category :
       mov::core::every_hwm_category | std::views::drop(1)) {
    const std::size_t index = mov::test::must(mov::core::class_index(category));
    CHECK(of_category(fill, category) ==
          mov::ui::css(eight_colors().at(static_cast<qsizetype>(index))));
    CHECK(of_category(stroke, category) == mov::ui::css(Qt::white));
  }
  // Fewer colors than classes: nothing, not another class's.
  CHECK(of_category(style.markPaint({}, Qt::gray, Qt::white,
                                    Qt::transparent)["circle-color"],
                    mov::core::every_hwm_category.back()) ==
        "rgba(0, 0, 0, 0)");
}

TEST_CASE("the marks of the shown layers are drawn", "[station-style][marks]") {
  const StationStyle style;
  const QStringList shown{QStringLiteral("layer_2"), QStringLiteral("layer_9")};
  CHECK(compact(QJsonArray::fromVariantList(style.markFilter(shown))) ==
        R"(["any",["has","layer_2"],["has","layer_9"]])");
  CHECK(compact(QJsonArray::fromVariantList(style.markFilter({}))) ==
        R"(["any"])");
  CHECK(compact(style.markLayout(shown)) == R"({"visibility":"visible"})");
  CHECK(compact(style.markLayout({})) == R"({"visibility":"none"})");
}

TEST_CASE("a ring goes round a mark's own disc", "[station-style][marks]") {
  using mov::core::HwmCategory;
  const QJsonArray radius = mov::ui::ring_radius_expression();
  qsizetype at = 3;
  for (const auto& stop :
       mov::view::radius_stops(mov::view::MarkerKind::gauge)) {
    CAPTURE(stop.zoom.value());
    for (const HwmCategory category : mov::core::every_hwm_category) {
      const double drawn = mov::view::mark_radius(category, stop.zoom).value();
      // ["case", ["has", "letter"], a member's, r]: a mark is no member.
      CHECK(of_category(radius.at(at + 1), category)
                .toArray()
                .last()
                .toDouble() ==
            Catch::Approx(drawn + mov::view::ring_gap.value()));
      // Within the largest marker's: the labels keep clear of both.
      CHECK(drawn <= mov::view::radius_stops(mov::view::MarkerKind::gauge)
                         .back()
                         .radius.value());
    }
    at += 2;
  }
}

TEST_CASE("a ring sits outside the largest marker", "[station-style]") {
  using mov::ui::Ring;
  using mov::view::MarkerKind;
  // At every gauge stop the ring starts ring_gap beyond the marker, or
  // beyond the marks of a compared station; a prediction marker is never
  // larger than a gauge's, so it fits too.
  const QJsonArray radius = mov::ui::ring_radius_expression();
  const auto stops = mov::view::radius_stops(MarkerKind::gauge);
  REQUIRE(std::cmp_equal(radius.size(), 3 + 2 * stops.size()));
  qsizetype at = 3;
  for (const auto& stop : stops) {
    CHECK(radius.at(at).toDouble() == stop.zoom.value());
    const QJsonArray start = alone(radius.at(at + 1));
    REQUIRE(start.size() == 4);
    CHECK(start.at(0) == "case");
    CHECK(compact(start.at(1).toArray()) == R"(["has","letter"])");
    CHECK(start.at(2).toDouble() == stop.radius.value() + 6);
    CHECK(start.at(3).toDouble() ==
          stop.radius.value() + mov::view::ring_gap.value());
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

// Over satellite imagery (docs/gui-design.md §5.2).
TEST_CASE("a ring's halo fills its gap to the marker and shows outside it",
          "[station-style]") {
  const StationStyle style;
  for (const auto& [layer, width] :
       {std::pair{StationStyle::RingLayer::HoverRing, 2.0},
        std::pair{StationStyle::RingLayer::SelectionRing, 3.0}}) {
    const QJsonObject halo = style.ringHaloPaint(layer, Qt::white);
    const QJsonObject ring = style.ringPaint(layer, Qt::black);
    CHECK(halo["circle-color"] == "rgba(0, 0, 0, 0)");
    CHECK(halo["circle-stroke-color"] == "rgba(255, 255, 255, 1)");
    // ["case", ["has", "letter"], a member's, another station's].
    const QJsonArray widths = halo["circle-stroke-width"].toArray();
    REQUIRE(widths.size() == 4);
    const QJsonArray halos = halo["circle-radius"].toArray();
    const QJsonArray rings = ring["circle-radius"].toArray();
    REQUIRE(halos.size() == rings.size());
    const auto stops = mov::view::radius_stops(mov::view::MarkerKind::gauge);
    for (std::size_t i = 0; i < stops.size(); ++i) {
      const qsizetype at = 4 + (2 * static_cast<qsizetype>(i));
      const QJsonArray from = alone(halos.at(at));
      const QJsonArray drawn = alone(rings.at(at));
      // Round a member, whose marks have their halo, from the ring on.
      CHECK(from.at(2) == drawn.at(2));
      CHECK(from.at(3).toDouble() == stops[i].radius.value());
      for (const qsizetype which : {2, 3}) {
        CHECK(from.at(which).toDouble() + widths.at(which).toDouble() ==
              Catch::Approx(drawn.at(which).toDouble() + width + 1.0));
      }
    }
  }
  CHECK(style.ringHaloLayerId(StationStyle::RingLayer::HoverRing) ==
        "hover-ring-halo");
  CHECK(style.ringHaloLayerId(StationStyle::RingLayer::SelectionRing) ==
        "selection-ring-halo");
  CHECK(compact(style.ringHaloLayout(true)) == R"({"visibility":"visible"})");
  CHECK(compact(style.ringHaloLayout(false)) == R"({"visibility":"none"})");
}

// docs/chart-design.md §7.3.
TEST_CASE("a compared station's ring is in its slot's color, on a halo",
          "[station-style][compare]") {
  const StationStyle style;
  const QList<QColor> colors{Qt::red,  Qt::green,   Qt::blue,
                             Qt::cyan, Qt::magenta, Qt::yellow};
  const QJsonObject halo = style.compareHaloPaint(Qt::white);
  const QJsonObject ring = style.compareRingPaint(colors, false);
  const QJsonObject filled = style.compareRingPaint(colors, true);
  CHECK(halo["circle-color"] == "rgba(0, 0, 0, 0)");
  CHECK(halo["circle-stroke-color"] == "rgba(255, 255, 255, 1)");
  CHECK(ring["circle-color"] == "rgba(0, 0, 0, 0)");
  CHECK(compact(ring["circle-stroke-color"].toArray()) ==
        R"js(["match",["get","letter"],"A","rgba(255, 0, 0, 1)",)js"
        R"js("B","rgba(0, 255, 0, 1)","C","rgba(0, 0, 255, 1)",)js"
        R"js("D","rgba(0, 255, 255, 1)","E","rgba(255, 0, 255, 1)",)js"
        R"js("F","rgba(255, 255, 0, 1)","rgba(0, 0, 0, 0)"])js");

  // From the marker: the gap, the ring, then the halo's rest. The highlighted
  // one fills the gap and ends where the others do.
  CHECK(halo["circle-stroke-width"] == 6.0);
  CHECK(ring["circle-stroke-width"] == 3.0);
  CHECK(filled["circle-stroke-width"] == 5.0);
  CHECK(filled["circle-stroke-color"] == ring["circle-stroke-color"]);
  const QJsonArray halo_radius = halo["circle-radius"].toArray();
  const QJsonArray ring_radius = ring["circle-radius"].toArray();
  const QJsonArray filled_radius = filled["circle-radius"].toArray();
  const auto stops = mov::view::radius_stops(mov::view::MarkerKind::gauge);
  REQUIRE(std::cmp_equal(halo_radius.size(), 3 + 2 * stops.size()));
  REQUIRE(ring_radius.size() == halo_radius.size());
  CHECK(filled_radius == halo_radius);
  qsizetype at = 3;
  for (const auto& stop : stops) {
    CHECK(halo_radius.at(at).toDouble() == stop.zoom.value());
    CHECK(otherwise(halo_radius.at(at + 1)).toDouble() == stop.radius.value());
    CHECK(ring_radius.at(at).toDouble() == stop.zoom.value());
    CHECK(otherwise(ring_radius.at(at + 1)).toDouble() ==
          stop.radius.value() + 2);
    at += 2;
  }
}

// The order of two stations' marks: by layer, not by the source's order.
TEST_CASE("the highlighted member has layers of its own",
          "[station-style][compare]") {
  using Mark = StationStyle::CompareMarkLayer;
  const StationStyle style;
  QStringList ids;
  for (const Mark mark :
       {Mark::CompareHalo, Mark::CompareRing, Mark::CompareLetter}) {
    ids << style.compareLayerId(mark, false)
        << style.compareLayerId(mark, true);
  }
  CHECK(ids == QStringList{"compare-halo", "compare-halo-highlighted",
                           "compare-ring", "compare-ring-highlighted",
                           "compare-letter", "compare-letter-highlighted"});
  CHECK(style.compareFilter(true) ==
        QVariantList{"==", QVariantList{"get", "highlighted"}, true});
  CHECK(style.compareFilter(false) ==
        QVariantList{"==", QVariantList{"get", "highlighted"}, false});
}

TEST_CASE("a compared station's letter sits at its ring's top right",
          "[station-style][compare]") {
  const StationStyle style;
  CHECK(StationStyle::compareLetters() ==
        QStringList{"A", "B", "C", "D", "E", "F"});
  CHECK(style.compareImage(QStringLiteral("C"), false) == "compare-C-light");
  CHECK(style.compareImage(QStringLiteral("C"), true) == "compare-C-dark");
  // A 15 px disc in its outline.
  CHECK(StationStyle::compareSpriteSize() == 18.0);

  // Each sprite at 1 / the ratio it was drawn at: they are not all drawn anew
  // at once. E has none yet: its size changes when it comes, so that MapLibre
  // lays the letters out again.
  const QJsonObject layout =
      style.compareLetterLayout({1, 2, 2, 2, 0, 2}, true);
  CHECK(compact(layout["icon-image"].toArray()) ==
        R"(["concat","compare-",["get","letter"],"-dark"])");
  CHECK(compact(layout["icon-size"].toArray()) ==
        R"(["match",["get","letter"],"A",1,"B",0.5,"C",0.5,"D",0.5,"E",0,)"
        R"("F",0.5,0])");
  CHECK(layout["icon-allow-overlap"].toBool());
  CHECK(layout["icon-ignore-placement"].toBool());
  CHECK(layout["symbol-z-order"] == "source");
  // Those at one place in a column, a disc of 18 px each: icon-offset is in the
  // sprite's own pixels.
  const QJsonArray offset = layout["icon-offset"].toArray();
  REQUIRE(offset.size() == 2 + 2 * 6 + 1);
  CHECK(offset.at(4) == "B");
  CHECK(compact(offset.at(5).toArray()) ==
        R"(["match",["get","level"],0,["literal",[0,0]],1,["literal",[0,-36]],)"
        R"(2,["literal",[0,-72]],3,["literal",[0,-108]],)"
        R"(4,["literal",[0,-144]],["literal",[0,-180]]])");

  // Its center is 4 px beyond the ring, which ends 5 px from the marker.
  const QJsonObject paint = style.compareLetterPaint();
  CHECK(paint["icon-translate-anchor"] == "viewport");
  const QJsonArray translate = paint["icon-translate"].toArray();
  const auto stops = mov::view::radius_stops(mov::view::MarkerKind::gauge);
  REQUIRE(std::cmp_equal(translate.size(), 3 + 2 * stops.size()));
  qsizetype at = 3;
  for (const auto& stop : stops) {
    CHECK(translate.at(at).toDouble() == stop.zoom.value());
    const QJsonArray literal = translate.at(at + 1).toArray();
    REQUIRE(literal.at(0) == "literal");
    const double x = literal.at(1).toArray().at(0).toDouble();
    const double y = literal.at(1).toArray().at(1).toDouble();
    CHECK(x == -y);
    CHECK(std::hypot(x, y) == Catch::Approx(stop.radius.value() + 5 + 4));
    // Clear of the marker, and of the label beside the station, whose left
    // edge is at Tokens.space6, 24 px (MapStationLabel.qml).
    CHECK(std::hypot(x, y) - 9 >= stop.radius.value() - 1e-9);
    CHECK(x + 9 <= 24.0);
    at += 2;
  }
}
