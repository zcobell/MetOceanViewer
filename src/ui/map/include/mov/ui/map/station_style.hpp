// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QColor>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QtCore/QtTypes>
#include <algorithm>
#include <cstdint>
#include <string_view>

#include "mov/core/provider/station_type.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/view_scale.hpp"

/// The station layers' MapLibre style (docs/gui-design.md §5.2): paint,
/// layout and filter expressions built from view's tables (the radius
/// table, the layer table) and the colors QML takes from Tokens. The map's
/// QML (StationMapStyle.qml) calls them through StationStyle.
///
/// Who owns which part of a marker's look:
/// - view: the marker kind of each layer and the layers' draw order
///   (station_layer.hpp), the radius of each kind by zoom (marker.hpp).
///   Pick reads the same tables.
/// - here: the stroke widths, disc or ring, the opacity of inactive sites,
///   from which zoom and at what size the glyph shows, and every style id
///   (layer, source, image, sprite name: style_ids).
/// - StationMapStyle.qml: the colors (a fill token per provider, the
///   project palette, the stroke token, the glyph's color) and the glyph
///   icon per provider. The badges elsewhere take a source's color from
///   Tokens.sourceColor, the one table keyed by source token.
namespace mov::ui {

/// `rgba(r, g, b, a)`: a color as MapLibre reads CSS. QML writes a
/// translucent color as #AARRGGBB, which CSS reads as #RRGGBBAA.
[[nodiscard]] QString css(const QColor& color);

/// The style zoom from which a gauge draws its provider's glyph (decision
/// 99: below it the marker is too small to hold one), and the glyph's size
/// there; from glyph_full_size_zoom on it is glyph_pixel_size. Qt
/// Location's `zoomLevel` is the style zoom + 1 (its tiles are 256 px,
/// MapLibre's 512), so the map shows glyphs from `zoomLevel` 10.
inline constexpr view::StyleZoom glyph_min_zoom = *view::StyleZoom::make(9);
inline constexpr view::Pixels glyph_min_pixel_size = *view::Pixels::make(10);
inline constexpr view::StyleZoom glyph_full_size_zoom =
    *view::StyleZoom::make(12);
inline constexpr view::Pixels glyph_pixel_size = *view::Pixels::make(13);

/// Qt Location's `zoomLevel` at a style zoom: one more, as its tiles are
/// 256 px and MapLibre's 512. The one place QML zoom levels come from.
[[nodiscard]] constexpr double zoom_level_of(view::StyleZoom zoom) noexcept {
  return zoom.value() + 1.0;
}

/// The circle stroke a marker of `kind` has at a radius-table stop at
/// `zoom` (px): thin while the markers are small, 2 px once a gauge holds
/// its glyph. Between stops MapLibre interpolates the stroke linearly, as
/// it does the radius (circle_stroke_width_expression), so this is the
/// drawn width only at a stop. Drawn outside the circle's radius, so the
/// marker's whole radius (view::marker_radius) is the circle's plus this.
[[nodiscard]] constexpr double marker_stroke_width(
    view::MarkerKind kind, view::StyleZoom zoom) noexcept {
  const bool small = zoom < glyph_min_zoom;
  switch (kind) {
    case view::MarkerKind::gauge:
      return small ? 1.0 : 2.0;
    case view::MarkerKind::prediction:
      // A ring and nothing else: never thinner than 1.5 px.
      return small ? 1.5 : 2.0;
    case view::MarkerKind::project:
      break;
  }
  return 2.0;
}

/// `circle-radius`: `["interpolate", ["linear"], ["zoom"], z0, r0, ...]` at
/// the radius table's stops, each radius less the stroke there. Radius and
/// stroke are both linear between the same stops, so their sum, the drawn
/// marker, is view::marker_radius at every zoom: exactly what pick takes
/// it to be.
[[nodiscard]] QJsonArray circle_radius_expression(view::MarkerKind kind);
/// `circle-stroke-width` at the same stops (marker_stroke_width).
[[nodiscard]] QJsonArray circle_stroke_width_expression(view::MarkerKind kind);

namespace detail {

/// The circle's own radius (radius less stroke) at every stop of `kind`.
[[nodiscard]] constexpr bool fill_positive_at_stops(
    view::MarkerKind kind) noexcept {
  return std::ranges::all_of(
      view::radius_stops(kind), [kind](const view::RadiusStop& stop) {
        return stop.radius.value() - marker_stroke_width(kind, stop.zoom) > 0;
      });
}

/// Whether the gauge's disc at stop `zoom` holds a glyph of `size`.
[[nodiscard]] constexpr bool gauge_holds_glyph(view::StyleZoom zoom,
                                               view::Pixels size) noexcept {
  return std::ranges::any_of(
      view::radius_stops(view::MarkerKind::gauge),
      [zoom, size](const view::RadiusStop& stop) {
        return stop.zoom == zoom and
               2 * (stop.radius.value() -
                    marker_stroke_width(view::MarkerKind::gauge, zoom)) >=
                   size.value();
      });
}

}  // namespace detail

static_assert(std::ranges::all_of(view::every_marker_kind,
                                  detail::fill_positive_at_stops),
              "every marker has a circle inside its stroke");
static_assert(detail::gauge_holds_glyph(glyph_min_zoom, glyph_min_pixel_size),
              "glyph_min_zoom is a gauge stop whose disc holds the glyph");
static_assert(detail::gauge_holds_glyph(glyph_full_size_zoom, glyph_pixel_size),
              "glyph_full_size_zoom is a gauge stop whose disc holds the "
              "glyph");

/// The rings round the hovered and the selected station (docs/gui-design.md
/// §5.5, layers 6 and 7 of §5.2): each a one-feature source and a circle
/// layer above every station layer.
enum class Ring : std::uint8_t { hover, selection };

/// How far out from the marker a ring starts. A ring is drawn around a
/// gauge's marker, the largest of the catalog markers, whatever the
/// station's kind.
inline constexpr view::Pixels ring_gap = *view::Pixels::make(2);

/// A ring's stroke: the selection's is the stronger.
[[nodiscard]] constexpr view::Pixels ring_width(Ring ring) noexcept {
  return ring == Ring::selection ? *view::Pixels::make(3)
                                 : *view::Pixels::make(2);
}

/// `circle-radius` of a ring: view::marker_radius of a gauge plus ring_gap
/// at each of the gauge's radius stops; the stroke is drawn outside it.
[[nodiscard]] QJsonArray ring_radius_expression();

/// The style ids of a ring: its circle layer and its GeoJSON source.
struct RingStyleIds {
  std::string_view layer;
  std::string_view source;
};

[[nodiscard]] constexpr RingStyleIds style_ids(Ring ring) noexcept {
  return ring == Ring::selection
             ? RingStyleIds{.layer = "selection-ring", .source = "selection"}
             : RingStyleIds{.layer = "hover-ring", .source = "hover"};
}

/// The style ids of the project layers' circle layer and source.
inline constexpr RingStyleIds project_style_ids{.layer = "project-stations",
                                                .source = "project"};

/// The style ids of a catalog layer's parameters in StationMapStyle.qml.
struct LayerStyleIds {
  /// The circle layer ("coops-gauges").
  std::string_view circle;
  /// The glyph symbol layer over it ("coops-gauges-glyph"); empty for
  /// CO-OPS predictions, which draw no glyph.
  std::string_view glyph;
  /// The GeoJSON source, one per provider ("coops").
  std::string_view source;
  /// The glyph's sprite name (GlyphSprite::name, "coops") and, as
  /// `glyph-<name>`, its style image; empty when there is no glyph.
  std::string_view glyph_name;
};

[[nodiscard]] constexpr LayerStyleIds style_ids(
    view::CatalogLayer layer) noexcept {
  switch (layer) {
    case view::CatalogLayer::coops_gauges:
      return {.circle = "coops-gauges",
              .glyph = "coops-gauges-glyph",
              .source = "coops",
              .glyph_name = "coops"};
    case view::CatalogLayer::ndbc:
      return {.circle = "ndbc",
              .glyph = "ndbc-glyph",
              .source = "ndbc",
              .glyph_name = "ndbc"};
    case view::CatalogLayer::usgs:
      return {.circle = "usgs",
              .glyph = "usgs-glyph",
              .source = "usgs",
              .glyph_name = "usgs"};
    case view::CatalogLayer::coops_predictions:
      break;
  }
  return {.circle = "coops-predictions",
          .glyph = {},
          .source = "coops",
          .glyph_name = {}};
}

/// The types of `tokens` (core::to_token); a token that names no type is
/// left out. The tokens come from StationLayers::shownTypes, their one
/// producer, which writes only core::to_token's.
[[nodiscard]] core::TypeSet types_of(const QStringList& tokens);

/// The stations `layer` draws when `shown` are shown: those with a type of
/// the layer's that is shown, `["any", ["==", ["get", token], true], ...]`
/// (each feature has `true` under each of its types' tokens). With none,
/// `["any"]`, which draws nothing.
[[nodiscard]] QJsonArray layer_filter(view::CatalogLayer layer,
                                      core::TypeSet shown);
/// Whether `layer` has a shown type: its `visibility`, so a layer with
/// none costs nothing to draw.
[[nodiscard]] bool layer_visible(view::CatalogLayer layer,
                                 core::TypeSet shown) noexcept;

/// The opacity of a marker by its feature's `active`: dimmed for a site
/// that reports no current data (a USGS site with `active: false`,
/// decision 92), full otherwise.
inline constexpr double inactive_opacity = 0.45;

/// The station layers' expressions for QML: one instance in
/// StationMapStyle.qml, stateless. Each method is a function of its
/// arguments, so a QML binding that passes Tokens' colors or the shown
/// types is evaluated again when they change. Registered for QML by ui as
/// `StationStyle` (src/ui/qml_types/map_types.hpp). Not final: QML's
/// registration derives from it.
class StationStyle : public QObject {
  Q_OBJECT
  /// glyph_min_zoom, the glyph layers' `minzoom` (a style zoom: Qt
  /// Location's zoomLevel is one more).
  Q_PROPERTY(double glyphMinZoom READ glyphMinZoom CONSTANT FINAL)
  /// glyph_min_zoom as Qt Location's zoomLevel (zoom_level_of): the least
  /// zoom a fly-to ends at (docs/gui-design.md §5.5).
  Q_PROPERTY(double glyphMinZoomLevel READ glyphMinZoomLevel CONSTANT FINAL)
  /// glyph_pixel_size: the glyph sprites' size, in logical px.
  Q_PROPERTY(double glyphPixelSize READ glyphPixelSize CONSTANT FINAL)

 public:
  /// view::CatalogLayer, as QML names it (`StationStyle.Usgs`).
  enum class Layer : quint8 { CoopsGauges, Ndbc, Usgs, CoopsPredictions };
  Q_ENUM(Layer)
  /// ui::Ring, as QML names it (`StationStyle.SelectionRing`).
  enum class RingLayer : quint8 { HoverRing, SelectionRing };
  Q_ENUM(RingLayer)

  explicit StationStyle(QObject* parent = nullptr);
  StationStyle(const StationStyle&) = delete;
  StationStyle& operator=(const StationStyle&) = delete;
  StationStyle(StationStyle&&) = delete;
  StationStyle& operator=(StationStyle&&) = delete;
  ~StationStyle() override;

  [[nodiscard]] static double glyphMinZoom() noexcept {
    return glyph_min_zoom.value();
  }
  [[nodiscard]] static double glyphMinZoomLevel() noexcept {
    return zoom_level_of(glyph_min_zoom);
  }
  [[nodiscard]] static double glyphPixelSize() noexcept {
    return glyph_pixel_size.value();
  }

  // QML calls Q_INVOKABLEs on an instance, and moc makes no static ones.
  // NOLINTBEGIN(readability-convert-member-functions-to-static)

  /// css(color).
  Q_INVOKABLE QString css(const QColor& color) const;
  /// The layer's FilterParameter expression (layer_filter) for the shown
  /// types' tokens (StationLayers::shownTypes).
  Q_INVOKABLE QVariantList filter(Layer layer,
                                  const QStringList& shownTypes) const;
  /// The circle layer's layout: its visibility.
  Q_INVOKABLE QJsonObject circleLayout(Layer layer,
                                       const QStringList& shownTypes) const;
  /// The circle layer's paint: a disc of `fill` with a `stroke` ring, or
  /// for CO-OPS predictions a ring of `fill` and no disc; dimmed where
  /// `active` is false.
  Q_INVOKABLE QJsonObject circlePaint(Layer layer, const QColor& fill,
                                      const QColor& stroke) const;
  /// style_ids(layer): the circle layer's id, the glyph layer's, the
  /// source's, and the glyph sprite's name (the last two empty for CO-OPS
  /// predictions).
  Q_INVOKABLE QString layerId(Layer layer) const;
  Q_INVOKABLE QString glyphLayerId(Layer layer) const;
  Q_INVOKABLE QString sourceId(Layer layer) const;
  Q_INVOKABLE QString glyphName(Layer layer) const;
  /// The token of the provider the layer draws (core::to_token of its
  /// view::info(layer).source): its row of Tokens.sourceStyles.
  Q_INVOKABLE QString sourceToken(Layer layer) const;
  /// The style image id of the layer's glyph, `glyph-<glyphName>`
  /// ("glyph-usgs"); empty for CO-OPS predictions.
  Q_INVOKABLE QString glyphImage(Layer layer) const;
  /// The glyph layer's layout: the image at glyphPixelSize / pixel ratio
  /// (the sprite is drawn at a pixel ratio, GlyphSprite's
  /// pathDevicePixelRatio, and MapLibre takes every image at ratio 1),
  /// placed whatever overlaps it, and the visibility.
  Q_INVOKABLE QJsonObject glyphLayout(Layer layer,
                                      const QStringList& shownTypes,
                                      double devicePixelRatio) const;
  /// The glyph layer's paint: dimmed where `active` is false.
  Q_INVOKABLE QJsonObject glyphPaint() const;
  /// A ring's paint: no fill, a stroke of `color` (ring_width) at
  /// ring_radius_expression.
  Q_INVOKABLE QJsonObject ringPaint(RingLayer ring, const QColor& color) const;
  /// style_ids(ring): the ring's circle layer and its source.
  Q_INVOKABLE QString ringLayerId(RingLayer ring) const;
  Q_INVOKABLE QString ringSourceId(RingLayer ring) const;

  // The project layers (G13): one source holds every layer's stations, each
  // feature marked with its layer's property (view::project_property), and
  // one circle layer draws them, its filter and colors keyed by that
  // property. `mapLayers` is ProjectLayerListModel.mapLayers, read by
  // view::project_map_layer's keys.

  /// project_style_ids: the project circle layer and its source.
  Q_INVOKABLE QString projectLayerId() const;
  Q_INVOKABLE QString projectSourceId() const;
  /// `["any", ["has", "layer_7"], ...]` over the shown layers; a filter
  /// that keeps nothing when none is.
  Q_INVOKABLE QVariantList projectFilter(const QVariantList& mapLayers) const;
  /// Visible while a layer is shown.
  Q_INVOKABLE QJsonObject projectLayout(const QVariantList& mapLayers) const;
  /// A ring (no fill: a hollow marker, told from a catalog's disc) in the
  /// layer's palette color, `palette[slot]`, at the project radii; a slot
  /// outside the palette is `fallback` (Tokens.sourceStyle's policy).
  Q_INVOKABLE QJsonObject projectPaint(const QVariantList& mapLayers,
                                       const QVariantList& palette,
                                       const QColor& fallback) const;

  // NOLINTEND(readability-convert-member-functions-to-static)
};

/// The ring of a QML RingLayer.
[[nodiscard]] Ring to_ring(StationStyle::RingLayer ring) noexcept;

/// The view's layer of a QML Layer.
[[nodiscard]] view::CatalogLayer to_catalog_layer(
    StationStyle::Layer layer) noexcept;

}  // namespace mov::ui
