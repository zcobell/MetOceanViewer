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
#include <cstdint>

#include "mov/core/provider/station_type.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/station_layer.hpp"

/// The station layers' MapLibre style (docs/gui-design.md §5.2): paint,
/// layout and filter expressions built from view's tables (the radius
/// table, the layer table) and the colors QML takes from Tokens. The map's
/// QML (StationMapStyle.qml) calls them through StationStyle.
namespace mov::ui {

/// `rgba(r, g, b, a)`: a color as MapLibre reads CSS. QML writes a
/// translucent color as #AARRGGBB, which CSS reads as #RRGGBBAA.
[[nodiscard]] QString css(const QColor& color);

/// The circle stroke a marker of `kind` has at `zoom` (px): thin while the
/// markers are small, 2 px once a gauge holds its glyph. Drawn outside the
/// circle's radius, so the marker's whole radius (view::marker_radius) is
/// the circle's plus this.
[[nodiscard]] double marker_stroke_width(view::MarkerKind kind,
                                         view::StyleZoom zoom) noexcept;

/// `circle-radius`: `["interpolate", ["linear"], ["zoom"], z0, r0, ...]` at
/// the radius table's stops, each radius less the stroke there, so the
/// drawn marker is exactly as big as pick takes it to be.
[[nodiscard]] QJsonArray circle_radius_expression(view::MarkerKind kind);
/// `circle-stroke-width` at the same stops (marker_stroke_width).
[[nodiscard]] QJsonArray circle_stroke_width_expression(view::MarkerKind kind);

/// The style zoom from which a gauge draws its provider's glyph (decision
/// 99: below it the marker is too small to hold one), and the
/// glyph's size there and from zoom 12 on, in logical px.
inline constexpr double glyph_min_zoom = 9;
inline constexpr double glyph_min_pixel_size = 10;
inline constexpr double glyph_pixel_size = 13;

/// The types of `tokens` (core::to_token); a token that names no type is
/// left out.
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
  /// glyph_min_zoom, the glyph layers' `minzoom`.
  Q_PROPERTY(double glyphMinZoom READ glyphMinZoom CONSTANT FINAL)
  /// glyph_pixel_size: the glyph sprites' size, in logical px.
  Q_PROPERTY(double glyphPixelSize READ glyphPixelSize CONSTANT FINAL)

 public:
  /// view::CatalogLayer, as QML names it (`StationStyle.Usgs`).
  enum class Layer : std::uint8_t { CoopsGauges, Ndbc, Usgs, CoopsPredictions };
  Q_ENUM(Layer)

  explicit StationStyle(QObject* parent = nullptr);
  StationStyle(const StationStyle&) = delete;
  StationStyle& operator=(const StationStyle&) = delete;
  StationStyle(StationStyle&&) = delete;
  StationStyle& operator=(StationStyle&&) = delete;
  ~StationStyle() override;

  [[nodiscard]] static double glyphMinZoom() noexcept { return glyph_min_zoom; }
  [[nodiscard]] static double glyphPixelSize() noexcept {
    return glyph_pixel_size;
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
  /// The style image id of the layer's glyph ("glyph-usgs"). CO-OPS
  /// predictions draw none: empty.
  Q_INVOKABLE QString glyphImage(Layer layer) const;
  /// The glyph layer's layout: the image at glyphPixelSize / pixel ratio
  /// (the sprite is drawn at the screen's pixel ratio, and MapLibre takes
  /// every image at ratio 1), placed whatever overlaps it, and the
  /// visibility.
  Q_INVOKABLE QJsonObject glyphLayout(Layer layer,
                                      const QStringList& shownTypes,
                                      double devicePixelRatio) const;
  /// The glyph layer's paint: dimmed where `active` is false.
  Q_INVOKABLE QJsonObject glyphPaint() const;

  // NOLINTEND(readability-convert-member-functions-to-static)
};

/// The view's layer of a QML Layer.
[[nodiscard]] view::CatalogLayer to_catalog_layer(
    StationStyle::Layer layer) noexcept;

}  // namespace mov::ui
