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
#include <QVariantList>
#include <algorithm>
#include <span>
#include <string_view>

#include "mov/core/provider/station_type.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/view_scale.hpp"

namespace mov::ui {

namespace {

[[nodiscard]] QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

/// `["interpolate", ["linear"], ["zoom"], z0, value(stop0), ...]` over the
/// radius table's stops.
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
      .arg(QString::number(rgb.alphaF(), 'g', 3));
}

double marker_stroke_width(view::MarkerKind kind,
                           view::StyleZoom zoom) noexcept {
  const bool small = zoom.value() < glyph_min_zoom;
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

QJsonArray circle_radius_expression(view::MarkerKind kind) {
  return at_radius_stops(kind, [kind](const view::RadiusStop& stop) {
    return stop.radius.value() - marker_stroke_width(kind, stop.zoom);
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

QString StationStyle::glyphImage(Layer layer) const {
  switch (layer) {
    case Layer::CoopsGauges:
      return QStringLiteral("glyph-coops");
    case Layer::Ndbc:
      return QStringLiteral("glyph-ndbc");
    case Layer::Usgs:
      return QStringLiteral("glyph-usgs");
    case Layer::CoopsPredictions:
      break;
  }
  return {};
}

QJsonObject StationStyle::glyphLayout(Layer layer,
                                      const QStringList& shownTypes,
                                      double devicePixelRatio) const {
  // The sprite is glyph_pixel_size logical px, drawn at the pixel ratio;
  // MapLibre takes it at ratio 1, so it is scaled by 1 / ratio, and
  // shrunk to glyph_min_pixel_size where the glyph first shows.
  const double ratio = devicePixelRatio > 0 ? devicePixelRatio : 1.0;
  const double full = 1.0 / ratio;
  const double smallest = glyph_min_pixel_size / glyph_pixel_size / ratio;
  constexpr double full_size_zoom = 12;
  return QJsonObject{
      {QStringLiteral("icon-image"), glyphImage(layer)},
      {QStringLiteral("icon-size"),
       QJsonArray{QStringLiteral("interpolate"),
                  QJsonArray{QStringLiteral("linear")},
                  QJsonArray{QStringLiteral("zoom")}, glyph_min_zoom, smallest,
                  full_size_zoom, full}},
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

// NOLINTEND(readability-convert-member-functions-to-static)

}  // namespace mov::ui
