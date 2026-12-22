// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/map/station_style.hpp"

#include <QColor>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <algorithm>
#include <span>
#include <string_view>

#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/view_scale.hpp"

namespace mov::ui {

namespace {

[[nodiscard]] QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

/// `["interpolate", ["linear"], ["zoom"], z0, value(stop0), ...]` over the
/// radius table's stops. The radius and the stroke both go through here:
/// both linear between the same stops, so the drawn marker (their sum) is
/// view::marker_radius between stops too, and pick agrees with the drawing.
template <class F>
[[nodiscard]] QJsonArray at_radius_stops(view::MarkerKind kind, F value) {
  QJsonArray expression{QStringLiteral("interpolate"),
                        QJsonArray{QStringLiteral("linear")},
                        QJsonArray{QStringLiteral("zoom")}};
  for (const view::RadiusStop& stop : view::radius_stops(kind)) {
    expression.append(stop.zoom.value());
    expression.append(value(stop));
  }
  return expression;
}

/// `["case", ["==", ["get", "active"], false], inactive_opacity, 1]`.
[[nodiscard]] QJsonArray active_opacity() {
  return QJsonArray{
      QStringLiteral("case"),
      QJsonArray{QStringLiteral("=="),
                 QJsonArray{QStringLiteral("get"), QStringLiteral("active")},
                 false},
      inactive_opacity, 1.0};
}

[[nodiscard]] QString visibility(bool visible) {
  return visible ? QStringLiteral("visible") : QStringLiteral("none");
}

}  // namespace

QString css(const QColor& color) {
  const QColor rgb = color.toRgb();
  return QStringLiteral("rgba(%1, %2, %3, %4)")
      .arg(rgb.red())
      .arg(rgb.green())
      .arg(rgb.blue())
      .arg(QString::number(static_cast<double>(rgb.alphaF()), 'g', 3));
}

QJsonArray circle_radius_expression(view::MarkerKind kind) {
  return at_radius_stops(kind, [kind](const view::RadiusStop& stop) {
    return stop.radius.value() - marker_stroke_width(kind, stop.zoom);
  });
}

QJsonArray ring_radius_expression() {
  return at_radius_stops(view::MarkerKind::gauge,
                         [](const view::RadiusStop& stop) {
                           return stop.radius.value() + ring_gap.value();
                         });
}

QJsonArray circle_stroke_width_expression(view::MarkerKind kind) {
  return at_radius_stops(kind, [kind](const view::RadiusStop& stop) {
    return marker_stroke_width(kind, stop.zoom);
  });
}

core::TypeSet types_of(const QStringList& tokens) {
  core::TypeSet types;
  for (const core::StationType type : core::every_station_type) {
    if (tokens.contains(to_qstring(core::to_token(type)))) {
      types = types | core::TypeSet{type};
    }
  }
  return types;
}

QJsonArray layer_filter(view::CatalogLayer layer, core::TypeSet shown) {
  QJsonArray filter{QStringLiteral("any")};
  for (const core::StationType type : core::every_station_type) {
    if (view::info(layer).types.contains(type) and shown.contains(type)) {
      filter.append(QJsonArray{
          QStringLiteral("=="),
          QJsonArray{QStringLiteral("get"), to_qstring(core::to_token(type))},
          true});
    }
  }
  return filter;
}

bool layer_visible(view::CatalogLayer layer, core::TypeSet shown) noexcept {
  return std::ranges::any_of(
      core::every_station_type, [&](core::StationType type) {
        return view::info(layer).types.contains(type) and shown.contains(type);
      });
}

view::CatalogLayer to_catalog_layer(StationStyle::Layer layer) noexcept {
  switch (layer) {
    case StationStyle::Layer::CoopsGauges:
      return view::CatalogLayer::coops_gauges;
    case StationStyle::Layer::Ndbc:
      return view::CatalogLayer::ndbc;
    case StationStyle::Layer::Usgs:
      return view::CatalogLayer::usgs;
    case StationStyle::Layer::CoopsPredictions:
      break;
  }
  return view::CatalogLayer::coops_predictions;
}

Ring to_ring(StationStyle::RingLayer ring) noexcept {
  return ring == StationStyle::RingLayer::SelectionRing ? Ring::selection
                                                        : Ring::hover;
}

StationStyle::StationStyle(QObject* parent) : QObject{parent} {}

StationStyle::~StationStyle() = default;

// QML calls Q_INVOKABLEs on an instance, and moc makes no static ones.
// NOLINTBEGIN(readability-convert-member-functions-to-static)

QString StationStyle::css(const QColor& color) const { return ui::css(color); }

QVariantList StationStyle::filter(Layer layer,
                                  const QStringList& shownTypes) const {
  return layer_filter(to_catalog_layer(layer), types_of(shownTypes))
      .toVariantList();
}

QJsonObject StationStyle::circleLayout(Layer layer,
                                       const QStringList& shownTypes) const {
  return QJsonObject{{QStringLiteral("visibility"),
                      visibility(layer_visible(to_catalog_layer(layer),
                                               types_of(shownTypes)))}};
}

QJsonObject StationStyle::circlePaint(Layer layer, const QColor& fill,
                                      const QColor& stroke) const {
  const view::MarkerKind kind = view::info(to_catalog_layer(layer)).marker;
  const bool ring = kind == view::MarkerKind::prediction;
  return QJsonObject{
      {QStringLiteral("circle-radius"), circle_radius_expression(kind)},
      {QStringLiteral("circle-color"), ui::css(ring ? Qt::transparent : fill)},
      {QStringLiteral("circle-stroke-width"),
       circle_stroke_width_expression(kind)},
      {QStringLiteral("circle-stroke-color"), ui::css(ring ? fill : stroke)},
      {QStringLiteral("circle-opacity"), active_opacity()},
      {QStringLiteral("circle-stroke-opacity"), active_opacity()},
  };
}

QJsonObject StationStyle::ringPaint(RingLayer ring, const QColor& color) const {
  return QJsonObject{
      {QStringLiteral("circle-radius"), ring_radius_expression()},
      {QStringLiteral("circle-color"), ui::css(Qt::transparent)},
      {QStringLiteral("circle-stroke-width"),
       ring_width(to_ring(ring)).value()},
      {QStringLiteral("circle-stroke-color"), ui::css(color)},
  };
}

QString StationStyle::ringLayerId(RingLayer ring) const {
  return to_qstring(style_ids(to_ring(ring)).layer);
}

QString StationStyle::ringSourceId(RingLayer ring) const {
  return to_qstring(style_ids(to_ring(ring)).source);
}

QString StationStyle::layerId(Layer layer) const {
  return to_qstring(style_ids(to_catalog_layer(layer)).circle);
}

QString StationStyle::glyphLayerId(Layer layer) const {
  return to_qstring(style_ids(to_catalog_layer(layer)).glyph);
}

QString StationStyle::sourceId(Layer layer) const {
  return to_qstring(style_ids(to_catalog_layer(layer)).source);
}

QString StationStyle::sourceToken(Layer layer) const {
  return to_qstring(core::to_token(view::info(to_catalog_layer(layer)).source));
}

QString StationStyle::glyphName(Layer layer) const {
  return to_qstring(style_ids(to_catalog_layer(layer)).glyph_name);
}

QString StationStyle::glyphImage(Layer layer) const {
  const QString name = glyphName(layer);
  return name.isEmpty() ? QString{} : QStringLiteral("glyph-") + name;
}

QJsonObject StationStyle::glyphLayout(Layer layer,
                                      const QStringList& shownTypes,
                                      double devicePixelRatio) const {
  // The sprite is glyph_pixel_size logical px, drawn at the pixel ratio;
  // MapLibre takes it at ratio 1, so it is scaled by 1 / ratio, and
  // shrunk to glyph_min_pixel_size where the glyph first shows.
  const double ratio = devicePixelRatio > 0 ? devicePixelRatio : 1.0;
  const double full = 1.0 / ratio;
  const double smallest =
      glyph_min_pixel_size.value() / glyph_pixel_size.value() / ratio;
  return QJsonObject{
      {QStringLiteral("icon-image"), glyphImage(layer)},
      {QStringLiteral("icon-size"),
       QJsonArray{QStringLiteral("interpolate"),
                  QJsonArray{QStringLiteral("linear")},
                  QJsonArray{QStringLiteral("zoom")}, glyph_min_zoom.value(),
                  smallest, glyph_full_size_zoom.value(), full}},
      {QStringLiteral("icon-allow-overlap"), true},
      {QStringLiteral("icon-ignore-placement"), true},
      {QStringLiteral("visibility"),
       visibility(
           layer_visible(to_catalog_layer(layer), types_of(shownTypes)))},
  };
}

QJsonObject StationStyle::glyphPaint() const {
  return QJsonObject{{QStringLiteral("icon-opacity"), active_opacity()}};
}

namespace {

/// An entry of ProjectLayerListModel.mapLayers, read by
/// view::project_map_layer's keys.
struct ProjectMapLayer {
  QString property;
  int slot;
  bool shown;
};

[[nodiscard]] ProjectMapLayer project_map_layer_of(const QVariant& layer) {
  const QVariantMap row = layer.toMap();
  const auto value = [&row](std::string_view key) {
    return row.value(
        QString::fromLatin1(key.data(), static_cast<qsizetype>(key.size())));
  };
  return ProjectMapLayer{
      .property = value(view::project_map_layer::property).toString(),
      .slot = value(view::project_map_layer::slot).toInt(),
      .shown = value(view::project_map_layer::shown).toBool()};
}

}  // namespace

QString StationStyle::projectLayerId() const {
  return to_qstring(project_style_ids.layer);
}

QString StationStyle::projectSourceId() const {
  return to_qstring(project_style_ids.source);
}

QVariantList StationStyle::projectFilter(const QVariantList& mapLayers) const {
  QJsonArray any{QStringLiteral("any")};
  for (const QVariant& layer : mapLayers) {
    const ProjectMapLayer row = project_map_layer_of(layer);
    if (row.shown) {
      any.push_back(QJsonArray{QStringLiteral("has"), row.property});
    }
  }
  // ["any"] alone keeps nothing, as it should with no layer shown.
  return any.toVariantList();
}

QJsonObject StationStyle::projectLayout(const QVariantList& mapLayers) const {
  const bool any_shown = std::ranges::any_of(
      mapLayers,
      [](const QVariant& layer) { return project_map_layer_of(layer).shown; });
  return QJsonObject{{QStringLiteral("visibility"), visibility(any_shown)}};
}

QJsonObject StationStyle::projectPaint(const QVariantList& mapLayers,
                                       const QVariantList& palette,
                                       const QColor& fallback) const {
  // Tokens.sourceStyle's policy: a slot outside the palette is the
  // fallback color (Tokens warns of it).
  const auto color_of = [&](int slot) {
    return slot >= 0 and slot < palette.size()
               ? palette.at(slot).value<QColor>()
               : fallback;
  };
  // A feature no shown layer marks is filtered out; it would be the
  // fallback.
  QJsonValue stroke = ui::css(fallback);
  if (not mapLayers.isEmpty()) {
    QJsonArray by_layer{QStringLiteral("case")};
    for (const QVariant& layer : mapLayers) {
      const ProjectMapLayer row = project_map_layer_of(layer);
      by_layer.push_back(QJsonArray{QStringLiteral("has"), row.property});
      by_layer.push_back(ui::css(color_of(row.slot)));
    }
    by_layer.push_back(ui::css(fallback));
    stroke = by_layer;
  }
  constexpr view::MarkerKind kind = view::MarkerKind::project;
  return QJsonObject{
      {QStringLiteral("circle-radius"), circle_radius_expression(kind)},
      {QStringLiteral("circle-color"), ui::css(Qt::transparent)},
      {QStringLiteral("circle-stroke-width"),
       circle_stroke_width_expression(kind)},
      {QStringLiteral("circle-stroke-color"), stroke},
  };
}

// NOLINTEND(readability-convert-member-functions-to-static)

}  // namespace mov::ui
