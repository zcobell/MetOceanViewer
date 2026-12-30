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

#include "mov/core/hwm.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/view/compare_mark.hpp"
#include "mov/view/mark_payload.hpp"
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
/// `circle-radius` of a project station's ring: view::project_radius less the
/// stroke at the project's stops, by the ring its feature says it stands in
/// (view::project_feature::ring).
[[nodiscard]] QJsonArray project_radius_expression();
/// `circle-stroke-width` at the same stops (marker_stroke_width).
[[nodiscard]] QJsonArray circle_stroke_width_expression(view::MarkerKind kind);

/// The rim of a high-water mark's disc, from the outside in, at a stop of
/// view::mark_radius_stops: a dark edge, which the map cannot swallow whatever
/// the class's color is, and a light outline, which parts it from the marks it
/// lies on. A dry mark has neither: it is a ring of `dry`. All of it is within
/// view::mark_radius.
struct MarkRim {
  double edge;
  double outline;
  double dry;
};
[[nodiscard]] constexpr MarkRim mark_rim(view::StyleZoom zoom) noexcept {
  const bool small = zoom < *view::StyleZoom::make(8);
  return small ? MarkRim{.edge = 0.5, .outline = 0.5, .dry = 1.25}
               : MarkRim{.edge = 0.75, .outline = 1.25, .dry = 2.0};
}

/// The high-water marks' layers, bottom to top: the discs' edges, under every
/// disc, then the discs and the dry marks' rings.
enum class MarkStyleLayer : std::uint8_t { edge, disc };

[[nodiscard]] constexpr std::string_view style_id(
    MarkStyleLayer layer) noexcept {
  return layer == MarkStyleLayer::edge ? "hwm-edge" : "hwm";
}
inline constexpr std::string_view mark_source_id = "marks";

namespace detail {

/// Whether each mark has a disc of color, or a hollow, inside its rim; and
/// whether the ring about one, whose stops are the gauge's, meets every stop of
/// the marks.
[[nodiscard]] constexpr bool mark_stops_fit() noexcept {
  return std::ranges::all_of(
      core::every_hwm_category, [](core::HwmCategory category) {
        return std::ranges::all_of(
            view::mark_radius_stops(category),
            [](const view::RadiusStop& stop) {
              const MarkRim rim = mark_rim(stop.zoom);
              const double radius = stop.radius.value();
              return radius > rim.edge + rim.outline and radius > rim.dry and
                     std::ranges::contains(
                         view::radius_stops(view::MarkerKind::gauge), stop.zoom,
                         &view::RadiusStop::zoom);
            });
      });
}
static_assert(mark_stops_fit());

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
/// §5.5, layers 7 and 8 of §5.2): each a one-feature source and a circle
/// layer above every station layer.
enum class Ring : std::uint8_t { hover, selection };

/// A ring's stroke: the selection's is the stronger.
[[nodiscard]] constexpr view::Pixels ring_width(Ring ring) noexcept {
  return ring == Ring::selection ? *view::Pixels::make(3)
                                 : *view::Pixels::make(2);
}

/// The marks of the compared stations (docs/chart-design.md §7.3): one
/// source, a feature a member (app's MapMarks::compared, by the keys of
/// view::compare_feature), and a layer for each of these, twice: the
/// highlighted member's are of their own, above the others'. Layers alone order
/// two stations' marks everywhere; the order of a source's features holds
/// within one map tile only.
///
/// What one station may have at once, from the marker outward (round a gauge;
/// the marks of a smaller marker start at the same radius, so the map shows
/// between):
/// 1. the member's ring, in its slot's color, with the halo under it, which
///    also fills the gap to the marker. The highlighted member's ring fills the
///    gap too;
/// 2. the hover's or the selection's ring. On a station that is no member it
///    takes the first place;
/// 3. over all of them, at the top right, the member's letter
///    (view::compare_letter_offset). It is over every other station's rings
///    too.
/// So no mark of a station hides another of its own, and a member's looks the
/// same selected or not. A favorite has no mark on the map.
///
/// The halo and the letter's outline are MapPalette.markerStroke, on which
/// every slot's color has 3:1 (test_tokens). The marks can therefore be told
/// from whatever basemap lies under them.
enum class CompareLayer : std::uint8_t { halo, ring, letter };

/// The halo that shows outside the member's ring, which starts view::ring_gap
/// out from the marker, as the others do; the highlighted member's starts at
/// the marker.
inline constexpr view::Pixels compare_halo_width = *view::Pixels::make(1);
/// From a gauge's marker to the end of its member's halo, where the hover's or
/// the selection's ring starts.
inline constexpr view::Pixels compare_marks_width = *view::Pixels::make(
    view::compare_ring_end.value() + compare_halo_width.value());

/// The letter on its disc (view::compare_disc_size).
inline constexpr view::Pixels compare_letter_size = *view::Pixels::make(11);

/// The style ids of a compare layer, the highlighted member's or the others',
/// and of the source of all six.
[[nodiscard]] constexpr std::string_view style_id(CompareLayer layer,
                                                  bool highlighted) noexcept {
  switch (layer) {
    case CompareLayer::halo:
      return highlighted ? "compare-halo-highlighted" : "compare-halo";
    case CompareLayer::ring:
      return highlighted ? "compare-ring-highlighted" : "compare-ring";
    case CompareLayer::letter:
      break;
  }
  return highlighted ? "compare-letter-highlighted" : "compare-letter";
}
inline constexpr std::string_view compare_source_id = "compare";

/// `circle-radius` of the hover's or the selection's ring, the stroke drawn
/// outside it: at each of the gauge's radius stops, view::marker_radius plus
/// view::ring_gap, or plus compare_marks_width for a feature with a member's
/// letter. Round a nest of project rings (view::project_feature::widest) it is
/// view::project_radius of the outermost that is meant, if that is wider; the
/// compared stations' rings too. About a high-water mark
/// (view::mark_feature::category) it is view::mark_radius.
[[nodiscard]] QJsonArray ring_radius_expression();

/// `icon-translate` of the letters: at each of the gauge's radius stops, from
/// the station to the center of a letter at level 0
/// (view::compare_letter_offset).
[[nodiscard]] QJsonArray compare_letter_translate_expression();

/// What a ring's halo shows outside the ring, over satellite imagery only
/// (docs/gui-design.md §5.2): there the ring's color alone may be the
/// ground's.
inline constexpr view::Pixels ring_halo_width = *view::Pixels::make(1);

/// `circle-stroke-width` of the halo under `ring`, from view::marker_radius
/// to ring_halo_width outside the ring, so that it fills the ring's gap to the
/// marker; round a compared station, whose own halo is there already, from
/// the ring's inner edge. The halo's `circle-radius` is
/// ring_halo_radius_expression.
[[nodiscard]] QJsonArray ring_halo_width_expression(Ring ring);
[[nodiscard]] QJsonArray ring_halo_radius_expression();

/// The style ids of a ring: its circle layer and its GeoJSON source.
struct RingStyleIds {
  std::string_view layer;
  std::string_view source;
};

/// The style id of the layer of a ring's halo, which draws the ring's source.
[[nodiscard]] constexpr std::string_view halo_style_id(Ring ring) noexcept {
  return ring == Ring::selection ? "selection-ring-halo" : "hover-ring-halo";
}

[[nodiscard]] constexpr RingStyleIds style_ids(Ring ring) noexcept {
  return ring == Ring::selection
             ? RingStyleIds{.layer = "selection-ring", .source = "selection"}
             : RingStyleIds{.layer = "hover-ring", .source = "hover"};
}

/// The style ids of the project layers' circle layer and source.
inline constexpr RingStyleIds project_style_ids{.layer = "project-stations",
                                                .source = "project"};
/// The circle layer under the high-water marks that fills the same rings over
/// satellite imagery: a ring about a mark leaves the mark to be seen.
inline constexpr std::string_view project_fill_id = "project-fill";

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

/// A provider's glyph: its sprite's name (GlyphSprite::name, the sprite
/// file's stem) and its style image.
struct GlyphIds {
  std::string name;
  std::string image;
  friend bool operator==(const GlyphIds&, const GlyphIds&) = default;
};

/// The style ids of a catalog provider's parameters, all derived from its
/// token (core::to_token, "noaa_coops"), so a new provider needs none
/// written: its GeoJSON source is the token, and, when it has a glyph
/// (has_glyph), so is the glyph's sprite name, with `glyph-<token>` its
/// style image.
struct SourceStyleIds {
  std::string source;
  std::optional<GlyphIds> glyph;
  friend bool operator==(const SourceStyleIds&,
                         const SourceStyleIds&) = default;
};

[[nodiscard]] SourceStyleIds style_ids(core::DataSource source);

/// A catalog layer's glyph layer: its id and the sprite it draws (its
/// provider's glyph name).
struct GlyphLayerIds {
  std::string layer;
  std::string sprite;
  friend bool operator==(const GlyphLayerIds&, const GlyphLayerIds&) = default;
};

/// The style ids of a catalog layer's parameters in StationMapStyle.qml,
/// derived from its row of view's layer table: the circle layer is
/// `<provider token>-<marker kind>` ("noaa_coops-gauge",
/// "noaa_coops-prediction"; unique, as no two rows share both), the glyph
/// layer over it, when it draws one (draws_glyph), the same with `-glyph`,
/// and the source and glyph sprite are its provider's (style_ids(source)),
/// so the layer and the payload pick reads are the same provider's by
/// construction.
struct LayerStyleIds {
  std::string circle;
  std::string source;
  std::optional<GlyphLayerIds> glyph;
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

/// A catalog provider's map source as StationMapStyle.qml builds it
/// (StationStyle.sources): its GeoJSON source and, when it has a glyph,
/// the glyph's sprite and style image (style_ids(source)). A value,
/// registered for QML by ui as `mapSource` (src/ui/qml_types/map_types.hpp).
/// A default-constructed one, QML's default for a property of the type, is
/// no provider's: every text empty.
class MapSource {
  Q_GADGET
  /// The provider's token (core::to_token): its row of
  /// Tokens.sourceStyles and its StationLayers.source.
  Q_PROPERTY(QString token READ token CONSTANT FINAL)
  /// The GeoJSON source's style id.
  Q_PROPERTY(QString sourceId READ sourceId CONSTANT FINAL)
  /// Whether the provider has a glyph: then a sprite named glyphName and
  /// the style image glyphImage; both empty without.
  Q_PROPERTY(bool hasGlyph READ hasGlyph CONSTANT FINAL)
  Q_PROPERTY(QString glyphName READ glyphName CONSTANT FINAL)
  Q_PROPERTY(QString glyphImage READ glyphImage CONSTANT FINAL)

 public:
  MapSource() = default;
  explicit MapSource(view::Network network) noexcept : network_{network} {}

  [[nodiscard]] QString token() const;
  [[nodiscard]] QString sourceId() const;
  [[nodiscard]] bool hasGlyph() const;
  [[nodiscard]] QString glyphName() const;
  [[nodiscard]] QString glyphImage() const;

  friend bool operator==(const MapSource&, const MapSource&) = default;

 private:
  std::optional<view::Network> network_;
};

/// A catalog layer as StationMapStyle.qml builds it
/// (StationStyle.layersBottomUp): its circle layer and, over a gauge, its
/// glyph layer, each drawn from its provider's source (style_ids(layer)),
/// with the layer's expressions. Each method is a function of its
/// arguments, so a QML binding that passes Tokens' colors or the shown
/// types is evaluated again when they change. A value, registered for QML
/// by ui as `mapLayer`. A default-constructed one is no layer: empty ids,
/// a filter that keeps nothing, hidden.
class MapLayer {
  Q_GADGET
  /// The circle layer's style id.
  Q_PROPERTY(QString layerId READ layerId CONSTANT FINAL)
  /// Whether it draws its provider's glyph (draws_glyph): then a glyph
  /// layer glyphLayerId over the circle layer; empty without.
  Q_PROPERTY(bool hasGlyph READ hasGlyph CONSTANT FINAL)
  Q_PROPERTY(QString glyphLayerId READ glyphLayerId CONSTANT FINAL)
  /// The provider's map source, which both layers draw.
  Q_PROPERTY(mov::ui::MapSource source READ source CONSTANT FINAL)

 public:
  MapLayer() = default;
  explicit MapLayer(view::CatalogLayer layer) noexcept : layer_{layer} {}

  [[nodiscard]] QString layerId() const;
  [[nodiscard]] bool hasGlyph() const;
  [[nodiscard]] QString glyphLayerId() const;
  [[nodiscard]] MapSource source() const;

  /// The layer's FilterParameter expression (layer_filter) for the shown
  /// types' tokens (StationLayers::shownTypes).
  Q_INVOKABLE [[nodiscard]] QVariantList filter(
      const QStringList& shownTypes) const;
  /// The circle layer's layout: its visibility.
  Q_INVOKABLE [[nodiscard]] QJsonObject circleLayout(
      const QStringList& shownTypes) const;
  /// The circle layer's paint: a disc of `fill` with a `stroke` ring, or
  /// for a prediction layer a ring of `fill` round `inside` (transparent but
  /// over satellite imagery); dimmed where `active` is false.
  Q_INVOKABLE [[nodiscard]] QJsonObject circlePaint(const QColor& fill,
                                                    const QColor& stroke,
                                                    const QColor& inside) const;
  /// The glyph layer's layout: its provider's glyph image at
  /// glyphPixelSize / pixel ratio (the sprite is drawn at a pixel ratio,
  /// GlyphSprite's pathDevicePixelRatio, and MapLibre takes every image at
  /// ratio 1), placed whatever overlaps it, and the visibility. Hidden while
  /// the ratio is 0, that is without a sprite: MapLibre asks for a tile's
  /// images once and lays its symbols out without the missing ones, and an
  /// image that comes later is not drawn there until something else lays the
  /// tile out again. The change to visible does.
  Q_INVOKABLE [[nodiscard]] QJsonObject glyphLayout(
      const QStringList& shownTypes, double devicePixelRatio) const;

  friend bool operator==(const MapLayer&, const MapLayer&) = default;

 private:
  std::optional<view::CatalogLayer> layer_;
};

/// The station layers' expressions for QML: one instance in
/// StationMapStyle.qml, stateless. The catalog's parameters are made from
/// the tables, as values: `sources`, one per catalog provider
/// (view::network_table), and `layersBottomUp`, one per row of view's
/// layer table, so the QML names no provider and no layer, and passes no
/// row number back. Registered for QML by ui as `StationStyle`
/// (src/ui/qml_types/map_types.hpp). Not final: QML's registration derives
/// from it.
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
  /// The catalog providers' map sources, in network_table's order.
  Q_PROPERTY(QList<mov::ui::MapSource> sources READ sources CONSTANT FINAL)
  /// The catalog layers in draw order, bottom to top (view's layer table
  /// reversed): the order the style adds them in.
  Q_PROPERTY(QList<mov::ui::MapLayer> layersBottomUp READ layersBottomUp
                 CONSTANT FINAL)
  /// The compare slots' letters, "A" to "F": Tokens.compareSlots[i] is the
  /// color of the i-th.
  Q_PROPERTY(QStringList compareLetters READ compareLetters CONSTANT FINAL)
  /// The letters' sprites, in logical px: view::compare_sprite_size,
  /// compare_letter_size and view::compare_disc_outline.
  Q_PROPERTY(double compareSpriteSize READ compareSpriteSize CONSTANT FINAL)
  Q_PROPERTY(double compareLetterSize READ compareLetterSize CONSTANT FINAL)
  Q_PROPERTY(double compareDiscOutline READ compareDiscOutline CONSTANT FINAL)

 public:
  /// ui::Ring, as QML names it (`StationStyle.SelectionRing`).
  enum class RingLayer : quint8 { HoverRing, SelectionRing };
  Q_ENUM(RingLayer)
  /// ui::CompareLayer, as QML names it.
  enum class CompareMarkLayer : quint8 {
    CompareHalo,
    CompareRing,
    CompareLetter
  };
  Q_ENUM(CompareMarkLayer)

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
  [[nodiscard]] static QList<MapSource> sources();
  [[nodiscard]] static QList<MapLayer> layersBottomUp();
  [[nodiscard]] static QStringList compareLetters();
  [[nodiscard]] static double compareSpriteSize() noexcept {
    return view::compare_sprite_size.value();
  }
  [[nodiscard]] static double compareLetterSize() noexcept {
    return compare_letter_size.value();
  }
  [[nodiscard]] static double compareDiscOutline() noexcept {
    return view::compare_disc_outline.value();
  }

  // QML calls Q_INVOKABLEs on an instance, and moc makes no static ones.
  // NOLINTBEGIN(readability-convert-member-functions-to-static)

  /// css(color).
  Q_INVOKABLE [[nodiscard]] QString css(const QColor& color) const;

  /// The glyph layer's paint: dimmed where `active` is false.
  Q_INVOKABLE [[nodiscard]] QJsonObject glyphPaint() const;
  /// The hover's or the selection's paint: no fill, a stroke of `color`
  /// (ring_width) at ring_radius_expression.
  Q_INVOKABLE [[nodiscard]] QJsonObject ringPaint(RingLayer ring,
                                                  const QColor& color) const;
  /// The paint of the halo under that ring, in `color`, and its layout: shown
  /// only over satellite imagery.
  Q_INVOKABLE [[nodiscard]] QJsonObject ringHaloPaint(
      RingLayer ring, const QColor& color) const;
  Q_INVOKABLE [[nodiscard]] QJsonObject ringHaloLayout(bool imagery) const;
  Q_INVOKABLE [[nodiscard]] QString ringHaloLayerId(RingLayer ring) const;
  /// style_ids(ring): the ring's circle layer and its source.
  Q_INVOKABLE [[nodiscard]] QString ringLayerId(RingLayer ring) const;
  Q_INVOKABLE [[nodiscard]] QString ringSourceId(RingLayer ring) const;

  // The compared stations' marks (CompareLayer).

  // Each layer is there twice: the highlighted member's, and the others'.

  Q_INVOKABLE [[nodiscard]] QString compareLayerId(CompareMarkLayer layer,
                                                   bool highlighted) const;
  Q_INVOKABLE [[nodiscard]] QString compareSourceId() const;
  /// The filter of the highlighted member's layers, or of the others'.
  Q_INVOKABLE [[nodiscard]] QVariantList compareFilter(bool highlighted) const;
  /// The style image, and the sprite's name, of a slot's letter in a theme:
  /// "compare-A-dark". A name per theme, as GlyphSprite asks of an image whose
  /// pixels follow it.
  Q_INVOKABLE [[nodiscard]] QString compareImage(const QString& letter,
                                                 bool dark) const;
  /// The halo's paint, in `color`.
  Q_INVOKABLE [[nodiscard]] QJsonObject compareHaloPaint(
      const QColor& color) const;
  /// The members' rings, each in its slot's color of `slotColors`
  /// (Tokens.compareSlots); the highlighted member's fills the gap to the
  /// marker too.
  Q_INVOKABLE [[nodiscard]] QJsonObject compareRingPaint(
      const QList<QColor>& slotColors, bool highlighted) const;
  /// The letters' layout: each feature's image in the theme, at 1 / the pixel
  /// ratio that its slot's sprite of that theme was drawn at
  /// (`devicePixelRatios`, by slot; 0 without a sprite), as many discs up as
  /// its level says (view::compare_letter_offset), placed whatever overlaps it,
  /// the source's last on top. A letter without a sprite has size
  /// 0, not the layer's `visibility`, so it hides no other; the size changes
  /// when the sprite comes, and MapLibre lays the tile out again (as
  /// MapLayer::glyphLayout).
  Q_INVOKABLE [[nodiscard]] QJsonObject compareLetterLayout(
      const QList<double>& devicePixelRatios, bool dark) const;
  /// The letters' paint: the place beside the station of one at level 0.
  Q_INVOKABLE [[nodiscard]] QJsonObject compareLetterPaint() const;

  // The high-water marks: one source holds every layer's, each feature with its
  // layer's property and its class (view::mark_feature), and two circle layers
  // draw them. `shown` is ProjectLayerListModel.shownMarks, the properties of
  // the layers shown.

  /// style_id(MarkStyleLayer) and the source's.
  Q_INVOKABLE [[nodiscard]] QString markEdgeLayerId() const;
  Q_INVOKABLE [[nodiscard]] QString markLayerId() const;
  Q_INVOKABLE [[nodiscard]] QString markSourceId() const;
  /// Keeps the marks of the shown layers.
  Q_INVOKABLE [[nodiscard]] QVariantList markFilter(
      const QStringList& shown) const;
  /// Visible while a layer is shown.
  Q_INVOKABLE [[nodiscard]] QJsonObject markLayout(
      const QStringList& shown) const;
  /// The discs' edges, in `color`.
  Q_INVOKABLE [[nodiscard]] QJsonObject markEdgePaint(
      const QColor& color) const;
  /// A disc in its class's color of `classColors` (MapPalette.hwmClasses,
  /// lowest first) with an outline of `outline`; a dry mark is a ring of `dry`
  /// round `inside` (transparent but over satellite imagery). As large as
  /// view::mark_radius, by its class.
  Q_INVOKABLE [[nodiscard]] QJsonObject markPaint(
      const QList<QColor>& classColors, const QColor& dry,
      const QColor& outline, const QColor& inside) const;

  // The project layers: one source holds every layer's stations, each
  // feature marked with its layer's property (view::project_property), and
  // one circle layer draws their rings, its filter and colors keyed by that
  // property; over satellite imagery another fills the rings, under the
  // high-water marks. `mapLayers` is ProjectLayerListModel.mapLayers, read by
  // view::project_map_layer's keys.

  /// project_style_ids: the project circle layer and its source.
  Q_INVOKABLE [[nodiscard]] QString projectLayerId() const;
  Q_INVOKABLE [[nodiscard]] QString projectFillLayerId() const;
  Q_INVOKABLE [[nodiscard]] QString projectSourceId() const;
  /// `["any", ["has", "layer_7"], ...]` over the shown layers; a filter
  /// that keeps nothing when none is, and never a station whose ring is not
  /// drawn (view::project_feature::undrawn).
  Q_INVOKABLE [[nodiscard]] QVariantList projectFilter(
      const QVariantList& mapLayers) const;
  /// Visible while a layer is shown; the inner rings of a nest are drawn over
  /// the outer.
  Q_INVOKABLE [[nodiscard]] QJsonObject projectLayout(
      const QVariantList& mapLayers) const;
  /// A ring (a hollow marker, told from a catalog's disc) in the layer's
  /// color, `colors[i]` for `mapLayers[i]` (MapPalette.layerColor), at
  /// project_radius_expression; `fallback` for one without.
  Q_INVOKABLE [[nodiscard]] QJsonObject projectPaint(
      const QVariantList& mapLayers, const QVariantList& colors,
      const QColor& fallback) const;
  /// projectLayout over satellite `imagery`; else hidden.
  Q_INVOKABLE [[nodiscard]] QJsonObject projectFillLayout(
      const QVariantList& mapLayers, bool imagery) const;
  /// The inside of the rings, `color`, on which they are told from any ground.
  Q_INVOKABLE [[nodiscard]] QJsonObject projectFillPaint(
      const QColor& color) const;

  // NOLINTEND(readability-convert-member-functions-to-static)
};

/// The ring of a QML RingLayer.
[[nodiscard]] Ring to_ring(StationStyle::RingLayer ring) noexcept;
/// The layer of a QML CompareMarkLayer.
[[nodiscard]] CompareLayer to_layer(
    StationStyle::CompareMarkLayer layer) noexcept;

}  // namespace mov::ui
