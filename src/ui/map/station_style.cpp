// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/map/station_style.hpp"

#include <QColor>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <QtCore/QtLogging>
#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/network_rows.hpp"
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

namespace {

/// A marker kind's word in a layer's style id.
[[nodiscard]] std::string_view marker_id(view::MarkerKind kind) noexcept {
  switch (kind) {
    case view::MarkerKind::gauge:
      return "gauge";
    case view::MarkerKind::prediction:
      return "prediction";
    case view::MarkerKind::project:
      break;
  }
  return "project";
}

}  // namespace

SourceStyleIds style_ids(core::DataSource source) {
  const std::string token{core::to_token(source)};
  if (not has_glyph(source)) {
    return {.source = token, .glyph_name = {}, .glyph_image = {}};
  }
  return {
      .source = token, .glyph_name = token, .glyph_image = "glyph-" + token};
}

LayerStyleIds style_ids(view::CatalogLayer layer) {
  const view::CatalogLayerInfo& row = view::info(layer);
  SourceStyleIds source = style_ids(row.source);
  std::string circle = source.source;
  circle += '-';
  circle += marker_id(row.marker);
  std::string glyph = draws_glyph(layer) ? circle + "-glyph" : std::string{};
  return {.circle = std::move(circle),
          .glyph = std::move(glyph),
          .source = std::move(source.source),
          .glyph_name = draws_glyph(layer) ? std::move(source.glyph_name)
                                           : std::string{}};
}

std::optional<view::CatalogLayer> catalog_layer_at(int row) noexcept {
  if (row < 0 or
      std::cmp_greater_equal(row, view::catalog_layer_table.size())) {
    return std::nullopt;
  }
  return view::catalog_layer_table[static_cast<std::size_t>(row)].layer;
}

std::optional<core::DataSource> network_source_at(int network) noexcept {
  if (network < 0 or
      std::cmp_greater_equal(network, view::network_table.size())) {
    return std::nullopt;
  }
  return view::network_table[static_cast<std::size_t>(network)].source;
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

namespace {

/// The layer numbered `row`, or a warning naming the call.
[[nodiscard]] std::optional<view::CatalogLayer> layer_or_warn(
    int row, const char* call) {
  const std::optional<view::CatalogLayer> layer = catalog_layer_at(row);
  if (not layer) {
    qWarning("StationStyle.%s: no catalog layer %d", call, row);
  }
  return layer;
}

/// The provider numbered `network`, or a warning naming the call.
[[nodiscard]] std::optional<core::DataSource> source_or_warn(int network,
                                                             const char* call) {
  const std::optional<core::DataSource> source = network_source_at(network);
  if (not source) {
    qWarning("StationStyle.%s: no catalog source %d", call, network);
  }
  return source;
}

}  // namespace

int StationStyle::sourceCount() noexcept {
  return static_cast<int>(view::network_table.size());
}

QList<int> StationStyle::layersBottomUp() {
  QList<int> rows;
  for (std::size_t row = view::catalog_layer_table.size(); row > 0; --row) {
    rows.push_back(static_cast<int>(row - 1));
  }
  return rows;
}

QString StationStyle::sourceId(int network) const {
  const auto source = source_or_warn(network, "sourceId");
  return source ? to_qstring(style_ids(*source).source) : QString{};
}

QString StationStyle::glyphName(int network) const {
  const auto source = source_or_warn(network, "glyphName");
  return source ? to_qstring(style_ids(*source).glyph_name) : QString{};
}

QString StationStyle::glyphImage(int network) const {
  const auto source = source_or_warn(network, "glyphImage");
  return source ? to_qstring(style_ids(*source).glyph_image) : QString{};
}

QString StationStyle::sourceToken(int network) const {
  const auto source = source_or_warn(network, "sourceToken");
  return source ? to_qstring(core::to_token(*source)) : QString{};
}

int StationStyle::layerSource(int layer) const {
  const auto found = layer_or_warn(layer, "layerSource");
  if (not found) {
    return -1;
  }
  // Every layer's source is a catalog provider (view's layer table).
  return static_cast<int>(
      view::network_index(view::info(*found).source).value_or(0));
}

QString StationStyle::layerId(int layer) const {
  const auto found = layer_or_warn(layer, "layerId");
  return found ? to_qstring(style_ids(*found).circle) : QString{};
}

QString StationStyle::glyphLayerId(int layer) const {
  const auto found = layer_or_warn(layer, "glyphLayerId");
  return found ? to_qstring(style_ids(*found).glyph) : QString{};
}

QVariantList StationStyle::filter(int layer,
                                  const QStringList& shownTypes) const {
  const auto found = layer_or_warn(layer, "filter");
  // ["any"] alone draws nothing.
  return found ? layer_filter(*found, types_of(shownTypes)).toVariantList()
               : QJsonArray{QStringLiteral("any")}.toVariantList();
}

QJsonObject StationStyle::circleLayout(int layer,
                                       const QStringList& shownTypes) const {
  const auto found = layer_or_warn(layer, "circleLayout");
  return QJsonObject{
      {QStringLiteral("visibility"),
       visibility(found and layer_visible(*found, types_of(shownTypes)))}};
}

QJsonObject StationStyle::circlePaint(int layer, const QColor& fill,
                                      const QColor& stroke) const {
  const auto found = layer_or_warn(layer, "circlePaint");
  if (not found) {
    return {};
  }
  const view::MarkerKind kind = view::info(*found).marker;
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

QJsonObject StationStyle::glyphLayout(int layer, const QStringList& shownTypes,
                                      double devicePixelRatio) const {
  const auto found = layer_or_warn(layer, "glyphLayout");
  if (not found) {
    return {};
  }
  // The sprite is glyph_pixel_size logical px, drawn at the pixel ratio;
  // MapLibre takes it at ratio 1, so it is scaled by 1 / ratio, and
  // shrunk to glyph_min_pixel_size where the glyph first shows.
  const double ratio = devicePixelRatio > 0 ? devicePixelRatio : 1.0;
  const double full = 1.0 / ratio;
  const double smallest =
      glyph_min_pixel_size.value() / glyph_pixel_size.value() / ratio;
  const bool glyph = draws_glyph(*found);
  return QJsonObject{
      {QStringLiteral("icon-image"),
       glyph ? to_qstring(style_ids(view::info(*found).source).glyph_image)
             : QString{}},
      {QStringLiteral("icon-size"),
       QJsonArray{QStringLiteral("interpolate"),
                  QJsonArray{QStringLiteral("linear")},
                  QJsonArray{QStringLiteral("zoom")}, glyph_min_zoom.value(),
                  smallest, glyph_full_size_zoom.value(), full}},
      {QStringLiteral("icon-allow-overlap"), true},
      {QStringLiteral("icon-ignore-placement"), true},
      {QStringLiteral("visibility"),
       visibility(glyph and layer_visible(*found, types_of(shownTypes)))},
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
