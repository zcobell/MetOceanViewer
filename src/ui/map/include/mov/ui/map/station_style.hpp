// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QColor>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QtCore/QtTypes>
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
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
///   (layer, source, image, sprite name: style_ids), derived from view's
///   tables and the provider tokens.
/// - Tokens.sourceStyles (the Design module), read by StationMapStyle.qml:
///   each provider's fill color and glyph icon, keyed by its token, as the
///   badges elsewhere take them; and the project palette, the stroke and
///   the glyph's color.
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

/// Whether a catalog layer draws its provider's glyph over its markers: a
/// gauge layer does; the CO-OPS prediction ring does not.
[[nodiscard]] constexpr bool draws_glyph(view::CatalogLayer layer) noexcept {
  return view::info(layer).marker == view::MarkerKind::gauge;
}

/// Whether any layer of `source` draws its glyph: the provider then has a
/// glyph sprite and its style image.
[[nodiscard]] constexpr bool has_glyph(core::DataSource source) noexcept {
  return std::ranges::any_of(
      view::every_catalog_layer, [source](view::CatalogLayer layer) {
        return view::info(layer).source == source and draws_glyph(layer);
      });
}

/// The style ids of a catalog provider's parameters, all derived from its
/// token (core::to_token, "noaa_coops"), so a new provider needs none
/// written: its GeoJSON source is the token, and, when it has a glyph
/// (has_glyph), so is the glyph's sprite name (GlyphSprite::name, the
/// sprite file's stem), with `glyph-<token>` its style image. Both glyph
/// ids are empty without a glyph.
struct SourceStyleIds {
  std::string source;
  std::string glyph_name;
  std::string glyph_image;
  friend bool operator==(const SourceStyleIds&,
                         const SourceStyleIds&) = default;
};

[[nodiscard]] SourceStyleIds style_ids(core::DataSource source);

/// The style ids of a catalog layer's parameters in StationMapStyle.qml,
/// derived from its row of view's layer table: the circle layer is
/// `<provider token>-<marker kind>` ("noaa_coops-gauge",
/// "noaa_coops-prediction"; unique, as no two rows share both), the glyph
/// layer over it the same with `-glyph` (empty when the layer draws no
/// glyph, draws_glyph), and the source and glyph sprite are its
/// provider's (style_ids(source)), so the layer and the payload pick
/// reads are the same provider's by construction.
struct LayerStyleIds {
  std::string circle;
  std::string glyph;
  std::string source;
  std::string glyph_name;
  friend bool operator==(const LayerStyleIds&, const LayerStyleIds&) = default;
};

[[nodiscard]] LayerStyleIds style_ids(view::CatalogLayer layer);

namespace detail {

[[nodiscard]] constexpr bool layer_ids_unique() noexcept {
  // The circle id is the pair (source, marker): no two rows may share it.
  return std::ranges::all_of(
      view::catalog_layer_table, [](const view::CatalogLayerInfo& row) {
        return std::ranges::count_if(
                   view::catalog_layer_table,
                   [&row](const view::CatalogLayerInfo& other) {
                     return other.source == row.source and
                            other.marker == row.marker;
                   }) == 1;
      });
}
static_assert(layer_ids_unique(),
              "each catalog layer has its own provider and marker kind");

}  // namespace detail

/// The catalog layer at place `row` of view's layer table (as
/// StationStyle's QML methods number the layers), or nullopt for a place
/// with none.
[[nodiscard]] std::optional<view::CatalogLayer> catalog_layer_at(
    int row) noexcept;

/// The catalog provider at place `network` of view::network_table (as
/// StationStyle's QML methods and StationLayers::source number them), or
/// nullopt for a place with none.
[[nodiscard]] std::optional<core::DataSource> network_source_at(
    int network) noexcept;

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
/// types is evaluated again when they change. The catalog's parameters
/// are made from the tables: `sourceCount` sources (one per catalog
/// provider, numbered by view::network_table, as StationLayers::source)
/// and the `layersBottomUp` layers (numbered by view's layer table), so
/// the QML names no provider and no layer. A number with no row gives an
/// empty id or expression and a warning. Registered for QML by ui as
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
  /// The number of catalog sources, one per catalog provider: sources
  /// 0 to sourceCount - 1.
  Q_PROPERTY(int sourceCount READ sourceCount CONSTANT FINAL)
  /// The catalog layers' numbers in draw order, bottom to top (view's
  /// layer table reversed): the order the style adds them in.
  Q_PROPERTY(QList<int> layersBottomUp READ layersBottomUp CONSTANT FINAL)

 public:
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
  [[nodiscard]] static int sourceCount() noexcept;
  [[nodiscard]] static QList<int> layersBottomUp();

  // QML calls Q_INVOKABLEs on an instance, and moc makes no static ones.
  // NOLINTBEGIN(readability-convert-member-functions-to-static)

  /// css(color).
  Q_INVOKABLE QString css(const QColor& color) const;

  // ---- a catalog source, by its place in view::network_table ----------

  /// style_ids(source): the GeoJSON source's id, and the glyph's sprite
  /// name and style image (empty for a provider without a glyph).
  Q_INVOKABLE QString sourceId(int network) const;
  Q_INVOKABLE QString glyphName(int network) const;
  Q_INVOKABLE QString glyphImage(int network) const;
  /// The provider's token (core::to_token): its row of
  /// Tokens.sourceStyles.
  Q_INVOKABLE QString sourceToken(int network) const;

  // ---- a catalog layer, by its place in view's layer table ------------

  /// The place in view::network_table of the provider the layer draws
  /// (its row's source), -1 for a layer with no row.
  Q_INVOKABLE int layerSource(int layer) const;
  /// style_ids(layer): the circle layer's id and the glyph layer's (empty
  /// when it draws no glyph).
  Q_INVOKABLE QString layerId(int layer) const;
  Q_INVOKABLE QString glyphLayerId(int layer) const;
  /// The layer's FilterParameter expression (layer_filter) for the shown
  /// types' tokens (StationLayers::shownTypes).
  Q_INVOKABLE QVariantList filter(int layer,
                                  const QStringList& shownTypes) const;
  /// The circle layer's layout: its visibility.
  Q_INVOKABLE QJsonObject circleLayout(int layer,
                                       const QStringList& shownTypes) const;
  /// The circle layer's paint: a disc of `fill` with a `stroke` ring, or
  /// for a prediction layer a ring of `fill` and no disc; dimmed where
  /// `active` is false.
  Q_INVOKABLE QJsonObject circlePaint(int layer, const QColor& fill,
                                      const QColor& stroke) const;
  /// The glyph layer's layout: its provider's glyph image at
  /// glyphPixelSize / pixel ratio (the sprite is drawn at a pixel ratio,
  /// GlyphSprite's pathDevicePixelRatio, and MapLibre takes every image at
  /// ratio 1), placed whatever overlaps it, and the visibility.
  Q_INVOKABLE QJsonObject glyphLayout(int layer, const QStringList& shownTypes,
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

}  // namespace mov::ui
