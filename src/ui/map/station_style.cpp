// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/map/station_style.hpp"

#include <QColor>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QLatin1Char>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "mov/core/hwm.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/view/compare_feature.hpp"
#include "mov/view/compare_mark.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/hwm_payload.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/ring_step.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/view_scale.hpp"

namespace mov::ui {

namespace {

[[nodiscard]] QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

/// A compared letter's style image is prefix + letter + suffix, a theme's.
[[nodiscard]] QString compare_image_prefix() {
  return QStringLiteral("compare-");
}
[[nodiscard]] QString compare_image_suffix(bool dark) {
  return dark ? QStringLiteral("-dark") : QStringLiteral("-light");
}

/// The letter of the slot at `index`, which must be below CompareSlot::count.
[[nodiscard]] QString letter_of(std::size_t index) {
  return view::CompareSlot::make(index)
      .transform([](view::CompareSlot slot) {
        return QString{QLatin1Char{slot.letter()}};
      })
      .value_or(QString{});
}

/// `["interpolate", ["linear"], ["zoom"], z0, value(stop0), ...]` over the
/// stops of a radius table. The radius and the stroke both go through here:
/// both linear between the same stops, so the drawn marker (their sum) is
/// view::marker_radius between stops too, and pick agrees with the drawing.
template <class F>
[[nodiscard]] QJsonArray at_stops(std::span<const view::RadiusStop> stops,
                                  F value) {
  QJsonArray expression{QStringLiteral("interpolate"),
                        QJsonArray{QStringLiteral("linear")},
                        QJsonArray{QStringLiteral("zoom")}};
  for (const view::RadiusStop& stop : stops) {
    expression.append(stop.zoom.value());
    expression.append(value(stop));
  }
  return expression;
}
template <class F>
[[nodiscard]] QJsonArray at_radius_stops(view::MarkerKind kind, F value) {
  return at_stops(view::radius_stops(kind), std::move(value));
}

/// `["case", ["has", "hwm_dry"], value(dry), ["has", "hwm_0"], ...,
/// otherwise]`: what a high-water mark's feature takes by its class
/// (view::hwm_feature), and any other feature.
template <class F>
[[nodiscard]] QJsonArray by_category(F value, const QJsonValue& otherwise) {
  QJsonArray expression{QStringLiteral("case")};
  for (const core::HwmCategory category : core::every_hwm_category) {
    expression.append(
        QJsonArray{QStringLiteral("has"),
                   to_qstring(view::hwm_feature::category(category))});
    expression.append(value(category));
  }
  expression.append(otherwise);
  return expression;
}

/// value(category, zoom) of a mark's feature at each stop of the marks' radius
/// table, whose zooms are the same for every class.
template <class F>
[[nodiscard]] QJsonArray at_hwm_stops(F value) {
  return at_stops(view::hwm_radius_stops(core::HwmCategory::dry),
                  [&value](const view::RadiusStop& stop) {
                    return by_category(
                        [&](core::HwmCategory category) {
                          return value(category, stop.zoom);
                        },
                        0.0);
                  });
}

/// `["any", ["has", property], ...]`: the features of these layers; alone it
/// keeps nothing.
[[nodiscard]] QJsonArray has_any(const QStringList& properties) {
  QJsonArray any{QStringLiteral("any")};
  for (const QString& property : properties) {
    any.append(QJsonArray{QStringLiteral("has"), property});
  }
  return any;
}

/// `["case", ["has", ring(last)], value(last), ..., value(0)]`: what a
/// project station's feature takes by the ring it stands in
/// (view::project_feature).
template <class F>
[[nodiscard]] QJsonArray by_ring(F value) {
  QJsonArray expression{QStringLiteral("case")};
  for (const view::RingStep step :
       view::RingStep::all | std::views::drop(1) | std::views::reverse) {
    expression.append(QJsonArray{
        QStringLiteral("has"), to_qstring(view::project_feature::ring(step))});
    expression.append(value(step));
  }
  expression.append(value(view::RingStep{}));
  return expression;
}

/// The radius table's stops for a mark round a station: value(r) at each, `r`
/// the marker's radius there, a gauge's or, about a nest of project rings
/// (view::project_feature::widest), its outermost's; or a high-water mark's
/// (view::hwm_feature::category), by its class.
template <class F>
[[nodiscard]] QJsonArray at_mark_stops(F value) {
  return at_radius_stops(
      view::MarkerKind::gauge, [&value](const view::RadiusStop& stop) {
        QJsonArray expression{
            QStringLiteral("match"),
            QJsonArray{QStringLiteral("get"),
                       to_qstring(view::project_feature::widest)}};
        for (const view::RingStep step :
             view::RingStep::all | std::views::drop(1)) {
          expression.append(static_cast<int>(step.index()));
          expression.append(
              value(std::max(stop.radius, view::project_radius(stop.zoom, step))
                        .value()));
        }
        expression.append(value(stop.radius.value()));
        return by_category(
            [&](core::HwmCategory category) {
              return QJsonValue{
                  value(view::hwm_radius(category, stop.zoom).value())};
            },
            expression);
      });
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

/// `["match", ["get", "letter"], "A", value(0), ..., fallback]`: what each
/// member's feature takes by its slot.
template <class F>
[[nodiscard]] QJsonArray by_slot(F value, const QJsonValue& fallback) {
  QJsonArray expression{QStringLiteral("match"),
                        QJsonArray{QStringLiteral("get"),
                                   to_qstring(view::compare_feature::letter)}};
  for (std::size_t i = 0; i < view::CompareSlot::count; ++i) {
    expression.append(letter_of(i));
    expression.append(value(static_cast<qsizetype>(i)));
  }
  expression.append(fallback);
  return expression;
}

/// `["match", ["get", "level"], 0, ["literal", [0, 0]], ..., the last's]`:
/// from a letter at level 0 to one at its feature's level, in the pixels of a
/// sprite drawn at `ratio`, as `icon-offset` counts.
[[nodiscard]] QJsonArray offset_by_level(double ratio) {
  const auto offset = [ratio](std::size_t level) {
    constexpr view::Pixels any = *view::Pixels::make(0);
    const double up = view::compare_letter_offset(any, level).y -
                      view::compare_letter_offset(any, 0).y;
    return QJsonArray{QStringLiteral("literal"), QJsonArray{0.0, up * ratio}};
  };
  constexpr std::size_t last = view::CompareSlot::count - 1;
  QJsonArray expression{QStringLiteral("match"),
                        QJsonArray{QStringLiteral("get"),
                                   to_qstring(view::compare_feature::level)}};
  for (std::size_t level = 0; level < last; ++level) {
    expression.append(static_cast<int>(level));
    expression.append(offset(level));
  }
  expression.append(offset(last));
  return expression;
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

QJsonArray project_radius_expression() {
  constexpr view::MarkerKind kind = view::MarkerKind::project;
  return at_radius_stops(kind, [](const view::RadiusStop& stop) {
    return by_ring([&stop](view::RingStep step) {
      return view::project_radius(stop.zoom, step).value() -
             marker_stroke_width(kind, stop.zoom);
    });
  });
}

namespace {

/// `["case", ["has", "letter"], member, other]`: what a ring's feature takes
/// round a compared station, and round any other.
[[nodiscard]] QJsonArray by_membership(double member, double other) {
  return QJsonArray{QStringLiteral("case"),
                    QJsonArray{QStringLiteral("has"),
                               to_qstring(view::compare_feature::letter)},
                    member, other};
}

}  // namespace

QJsonArray ring_radius_expression() {
  return at_mark_stops([](double radius) {
    return by_membership(radius + compare_marks_width.value(),
                         radius + view::ring_gap.value());
  });
}

QJsonArray ring_halo_radius_expression() {
  return at_mark_stops([](double radius) {
    return by_membership(radius + compare_marks_width.value(), radius);
  });
}

QJsonArray ring_halo_width_expression(Ring ring) {
  const double outside = ring_width(ring).value() + ring_halo_width.value();
  return by_membership(outside, view::ring_gap.value() + outside);
}

QJsonArray compare_letter_translate_expression() {
  return at_radius_stops(view::MarkerKind::gauge,
                         [](const view::RadiusStop& stop) {
                           const view::PixelOffset offset =
                               view::compare_letter_offset(stop.radius, 0);
                           return QJsonArray{QStringLiteral("literal"),
                                             QJsonArray{offset.x, offset.y}};
                         });
}

QJsonArray circle_stroke_width_expression(view::MarkerKind kind) {
  return at_radius_stops(kind, [kind](const view::RadiusStop& stop) {
    return marker_stroke_width(kind, stop.zoom);
  });
}

core::TypeSet types_of(const QStringList& tokens) {
  return core::TypeSet::where([&tokens](core::StationType type) {
    return tokens.contains(to_qstring(core::to_token(type)));
  });
}

QJsonArray layer_filter(view::CatalogLayer layer, core::TypeSet shown) {
  QJsonArray filter{QStringLiteral("any")};
  for (const core::StationType type : core::app_station_types) {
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
      core::app_station_types, [&](core::StationType type) {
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
  return {.source = token,
          .glyph = has_glyph(source)
                       ? std::optional{GlyphIds{.name = token,
                                                .image = "glyph-" + token}}
                       : std::nullopt};
}

LayerStyleIds style_ids(view::CatalogLayer layer) {
  const view::CatalogLayerInfo& row = view::info(layer);
  SourceStyleIds source = style_ids(row.source);
  std::string circle = source.source + '-' + std::string{marker_id(row.marker)};
  // A layer that draws a glyph is a gauge layer, so its provider has one
  // (has_glyph).
  std::optional<GlyphLayerIds> glyph =
      draws_glyph(layer)
          ? source.glyph.transform([&circle](const GlyphIds& ids) {
              return GlyphLayerIds{.layer = circle + "-glyph",
                                   .sprite = ids.name};
            })
          : std::nullopt;
  return {.circle = std::move(circle),
          .source = std::move(source.source),
          .glyph = std::move(glyph)};
}

// ---- MapSource ---------------------------------------------------------

QString MapSource::token() const {
  return network_
      .transform([](view::Network n) {
        return to_qstring(core::to_token(n.source()));
      })
      .value_or(QString{});
}

QString MapSource::sourceId() const {
  return network_
      .transform([](view::Network n) {
        return to_qstring(style_ids(n.source()).source);
      })
      .value_or(QString{});
}

bool MapSource::hasGlyph() const {
  return network_
      .transform([](view::Network n) { return has_glyph(n.source()); })
      .value_or(false);
}

QString MapSource::glyphName() const {
  return network_
      .and_then([](view::Network n) { return style_ids(n.source()).glyph; })
      .transform([](const GlyphIds& ids) { return to_qstring(ids.name); })
      .value_or(QString{});
}

QString MapSource::glyphImage() const {
  return network_
      .and_then([](view::Network n) { return style_ids(n.source()).glyph; })
      .transform([](const GlyphIds& ids) { return to_qstring(ids.image); })
      .value_or(QString{});
}

// ---- MapLayer ----------------------------------------------------------

QString MapLayer::layerId() const {
  return layer_
      .transform(
          [](view::CatalogLayer l) { return to_qstring(style_ids(l).circle); })
      .value_or(QString{});
}

bool MapLayer::hasGlyph() const {
  return layer_.transform(draws_glyph).value_or(false);
}

QString MapLayer::glyphLayerId() const {
  return layer_
      .and_then([](view::CatalogLayer l) { return style_ids(l).glyph; })
      .transform([](const GlyphLayerIds& ids) { return to_qstring(ids.layer); })
      .value_or(QString{});
}

MapSource MapLayer::source() const {
  return layer_
      .transform([](view::CatalogLayer l) {
        return MapSource{view::layer_network(l)};
      })
      .value_or(MapSource{});
}

QVariantList MapLayer::filter(const QStringList& shownTypes) const {
  // ["any"] alone draws nothing.
  return layer_
      .transform([&shownTypes](view::CatalogLayer l) {
        return layer_filter(l, types_of(shownTypes));
      })
      .value_or(QJsonArray{QStringLiteral("any")})
      .toVariantList();
}

QJsonObject MapLayer::circleLayout(const QStringList& shownTypes) const {
  const bool visible = layer_
                           .transform([&shownTypes](view::CatalogLayer l) {
                             return layer_visible(l, types_of(shownTypes));
                           })
                           .value_or(false);
  return QJsonObject{{QStringLiteral("visibility"), visibility(visible)}};
}

QJsonObject MapLayer::circlePaint(const QColor& fill, const QColor& stroke,
                                  const QColor& inside) const {
  if (not layer_) {
    return {};
  }
  const view::MarkerKind kind = view::info(*layer_).marker;
  const bool ring = kind == view::MarkerKind::prediction;
  return QJsonObject{
      {QStringLiteral("circle-radius"), circle_radius_expression(kind)},
      {QStringLiteral("circle-color"), ui::css(ring ? inside : fill)},
      {QStringLiteral("circle-stroke-width"),
       circle_stroke_width_expression(kind)},
      {QStringLiteral("circle-stroke-color"), ui::css(ring ? fill : stroke)},
      {QStringLiteral("circle-opacity"), active_opacity()},
      {QStringLiteral("circle-stroke-opacity"), active_opacity()},
  };
}

QJsonObject MapLayer::glyphLayout(const QStringList& shownTypes,
                                  double devicePixelRatio) const {
  if (not layer_) {
    return {};
  }
  // The sprite is glyph_pixel_size logical px, drawn at the pixel ratio;
  // MapLibre takes it at ratio 1, so it is scaled by 1 / ratio, and
  // shrunk to glyph_min_pixel_size where the glyph first shows.
  const bool drawn = devicePixelRatio > 0;
  const double ratio = drawn ? devicePixelRatio : 1.0;
  const double full = 1.0 / ratio;
  const double smallest =
      glyph_min_pixel_size.value() / glyph_pixel_size.value() / ratio;
  const bool glyph = draws_glyph(*layer_);
  return QJsonObject{
      {QStringLiteral("icon-image"), glyph ? source().glyphImage() : QString{}},
      {QStringLiteral("icon-size"),
       QJsonArray{QStringLiteral("interpolate"),
                  QJsonArray{QStringLiteral("linear")},
                  QJsonArray{QStringLiteral("zoom")}, glyph_min_zoom.value(),
                  smallest, glyph_full_size_zoom.value(), full}},
      {QStringLiteral("icon-allow-overlap"), true},
      {QStringLiteral("icon-ignore-placement"), true},
      {QStringLiteral("visibility"),
       visibility(glyph and drawn and
                  layer_visible(*layer_, types_of(shownTypes)))},
  };
}

// ---- StationStyle --------------------------------------------------------

Ring to_ring(StationStyle::RingLayer ring) noexcept {
  return ring == StationStyle::RingLayer::SelectionRing ? Ring::selection
                                                        : Ring::hover;
}

StationStyle::StationStyle(QObject* parent) : QObject{parent} {}

StationStyle::~StationStyle() = default;

// QML calls Q_INVOKABLEs on an instance, and moc makes no static ones.
// NOLINTBEGIN(readability-convert-member-functions-to-static)

QString StationStyle::css(const QColor& color) const { return ui::css(color); }

QList<MapSource> StationStyle::sources() {
  QList<MapSource> sources;
  for (const view::Network network : view::every_network) {
    sources.push_back(MapSource{network});
  }
  return sources;
}

QList<MapLayer> StationStyle::layersBottomUp() {
  QList<MapLayer> layers;
  for (const view::CatalogLayer layer :
       view::every_catalog_layer | std::views::reverse) {
    layers.push_back(MapLayer{layer});
  }
  return layers;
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

QJsonObject StationStyle::ringHaloPaint(RingLayer ring,
                                        const QColor& color) const {
  return QJsonObject{
      {QStringLiteral("circle-radius"), ring_halo_radius_expression()},
      {QStringLiteral("circle-color"), ui::css(Qt::transparent)},
      {QStringLiteral("circle-stroke-width"),
       ring_halo_width_expression(to_ring(ring))},
      {QStringLiteral("circle-stroke-color"), ui::css(color)},
  };
}

QJsonObject StationStyle::ringHaloLayout(bool imagery) const {
  return QJsonObject{{QStringLiteral("visibility"), visibility(imagery)}};
}

QString StationStyle::ringHaloLayerId(RingLayer ring) const {
  return to_qstring(halo_style_id(to_ring(ring)));
}

QString StationStyle::ringLayerId(RingLayer ring) const {
  return to_qstring(style_ids(to_ring(ring)).layer);
}

QString StationStyle::ringSourceId(RingLayer ring) const {
  return to_qstring(style_ids(to_ring(ring)).source);
}

// ---- the compared stations

CompareLayer to_layer(StationStyle::CompareMarkLayer layer) noexcept {
  switch (layer) {
    case StationStyle::CompareMarkLayer::CompareHalo:
      return CompareLayer::halo;
    case StationStyle::CompareMarkLayer::CompareRing:
      return CompareLayer::ring;
    case StationStyle::CompareMarkLayer::CompareLetter:
      break;
  }
  return CompareLayer::letter;
}

QStringList StationStyle::compareLetters() {
  QStringList letters;
  for (std::size_t i = 0; i < view::CompareSlot::count; ++i) {
    letters.push_back(letter_of(i));
  }
  return letters;
}

QString StationStyle::compareLayerId(CompareMarkLayer layer,
                                     bool highlighted) const {
  return to_qstring(style_id(to_layer(layer), highlighted));
}
QVariantList StationStyle::compareFilter(bool highlighted) const {
  return QJsonArray{QStringLiteral("=="),
                    QJsonArray{QStringLiteral("get"),
                               to_qstring(view::compare_feature::highlighted)},
                    highlighted}
      .toVariantList();
}
QString StationStyle::compareSourceId() const {
  return to_qstring(compare_source_id);
}
QString StationStyle::compareImage(const QString& letter, bool dark) const {
  return compare_image_prefix() + letter + compare_image_suffix(dark);
}
QJsonObject StationStyle::compareHaloPaint(const QColor& color) const {
  // From the marker on, so that the ring's gap is the halo's too.
  return QJsonObject{
      {QStringLiteral("circle-radius"),
       at_mark_stops([](double radius) { return radius; })},
      {QStringLiteral("circle-color"), ui::css(Qt::transparent)},
      {QStringLiteral("circle-stroke-width"), compare_marks_width.value()},
      {QStringLiteral("circle-stroke-color"), ui::css(color)},
  };
}

QJsonObject StationStyle::compareRingPaint(const QList<QColor>& slotColors,
                                           bool highlighted) const {
  const double width =
      (highlighted ? view::compare_ring_end : view::compare_ring_width).value();
  const double gap = view::compare_ring_end.value() - width;
  return QJsonObject{
      {QStringLiteral("circle-radius"),
       at_mark_stops([gap](double radius) { return radius + gap; })},
      {QStringLiteral("circle-color"), ui::css(Qt::transparent)},
      {QStringLiteral("circle-stroke-width"), width},
      {QStringLiteral("circle-stroke-color"),
       by_slot(
           [&slotColors](qsizetype slot) {
             return ui::css(slotColors.value(slot, Qt::transparent));
           },
           ui::css(Qt::transparent))},
  };
}

QJsonObject StationStyle::compareLetterLayout(
    const QList<double>& devicePixelRatios, bool dark) const {
  return QJsonObject{
      {QStringLiteral("icon-image"),
       QJsonArray{QStringLiteral("concat"), compare_image_prefix(),
                  QJsonArray{QStringLiteral("get"),
                             to_qstring(view::compare_feature::letter)},
                  compare_image_suffix(dark)}},
      {QStringLiteral("icon-size"),
       by_slot(
           [&devicePixelRatios](qsizetype slot) {
             const double ratio = devicePixelRatios.value(slot, 0.0);
             return ratio > 0 ? 1.0 / ratio : 0.0;
           },
           0.0)},
      {QStringLiteral("icon-offset"),
       by_slot(
           [&devicePixelRatios](qsizetype slot) {
             return offset_by_level(devicePixelRatios.value(slot, 0.0));
           },
           QJsonArray{QStringLiteral("literal"), QJsonArray{0.0, 0.0}})},
      {QStringLiteral("icon-allow-overlap"), true},
      {QStringLiteral("icon-ignore-placement"), true},
      {QStringLiteral("symbol-z-order"), QStringLiteral("source")},
  };
}

QJsonObject StationStyle::compareLetterPaint() const {
  return QJsonObject{
      {QStringLiteral("icon-translate"), compare_letter_translate_expression()},
      {QStringLiteral("icon-translate-anchor"), QStringLiteral("viewport")},
  };
}

QJsonObject StationStyle::glyphPaint() const {
  return QJsonObject{{QStringLiteral("icon-opacity"), active_opacity()}};
}

// ---- the high-water marks

QString StationStyle::hwmEdgeLayerId() const {
  return to_qstring(style_id(HwmStyleLayer::edge));
}

QString StationStyle::hwmLayerId() const {
  return to_qstring(style_id(HwmStyleLayer::disc));
}

QString StationStyle::hwmSourceId() const { return to_qstring(hwm_source_id); }

QVariantList StationStyle::hwmFilter(const QStringList& shown) const {
  return has_any(shown).toVariantList();
}

QJsonObject StationStyle::hwmLayout(const QStringList& shown) const {
  return QJsonObject{
      {QStringLiteral("visibility"), visibility(not shown.isEmpty())}};
}

QJsonObject StationStyle::hwmEdgePaint(const QColor& color) const {
  return QJsonObject{
      // None for a dry mark, whose ring is its edge.
      {QStringLiteral("circle-radius"),
       at_hwm_stops([](core::HwmCategory category, view::StyleZoom zoom) {
         return category == core::HwmCategory::dry
                    ? 0.0
                    : view::hwm_radius(category, zoom).value();
       })},
      {QStringLiteral("circle-color"), ui::css(color)},
  };
}

QJsonObject StationStyle::hwmPaint(const QList<QColor>& classColors,
                                   const QColor& dry, const QColor& outline,
                                   const QColor& inside) const {
  return QJsonObject{
      {QStringLiteral("circle-radius"),
       at_hwm_stops([](core::HwmCategory category, view::StyleZoom zoom) {
         const HwmRim rim = hwm_rim(zoom);
         return view::hwm_radius(category, zoom).value() -
                (category == core::HwmCategory::dry ? rim.dry
                                                    : rim.edge + rim.outline);
       })},
      {QStringLiteral("circle-stroke-width"),
       at_hwm_stops([](core::HwmCategory category, view::StyleZoom zoom) {
         const HwmRim rim = hwm_rim(zoom);
         return category == core::HwmCategory::dry ? rim.dry : rim.outline;
       })},
      {QStringLiteral("circle-color"),
       by_category(
           [&](core::HwmCategory category) {
             return core::class_index(category)
                 .transform([&](std::size_t index) {
                   return ui::css(classColors.value(
                       static_cast<qsizetype>(index), Qt::transparent));
                 })
                 .value_or(ui::css(inside));
           },
           ui::css(Qt::transparent))},
      {QStringLiteral("circle-stroke-color"),
       by_category(
           [&](core::HwmCategory category) {
             return ui::css(category == core::HwmCategory::dry ? dry : outline);
           },
           ui::css(Qt::transparent))},
  };
}

namespace {

/// An entry of ProjectLayerListModel.mapLayers, read by
/// view::project_map_layer's keys.
struct ProjectMapLayer {
  QString property;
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
      .shown = value(view::project_map_layer::shown).toBool()};
}

}  // namespace

QString StationStyle::projectLayerId() const {
  return to_qstring(project_style_ids.layer);
}

QString StationStyle::projectFillLayerId() const {
  return to_qstring(project_fill_id);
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
  // ["any"] alone keeps nothing, as it should with no layer shown. Nor is
  // anything drawn of a station whose place has rings enough.
  return QJsonArray{
      QStringLiteral("all"),
      QJsonArray{QStringLiteral("!"),
                 QJsonArray{QStringLiteral("has"),
                            to_qstring(view::project_feature::undrawn)}},
      any}
      .toVariantList();
}

QJsonObject StationStyle::projectLayout(const QVariantList& mapLayers) const {
  const bool any_shown = std::ranges::any_of(
      mapLayers,
      [](const QVariant& layer) { return project_map_layer_of(layer).shown; });
  return QJsonObject{
      {QStringLiteral("visibility"), visibility(any_shown)},
      // The narrower ring of a nest over the wider.
      {QStringLiteral("circle-sort-key"), by_ring([](view::RingStep step) {
         return -static_cast<int>(step.index());
       })}};
}

QJsonObject StationStyle::projectPaint(const QVariantList& mapLayers,
                                       const QVariantList& colors,
                                       const QColor& fallback) const {
  // A feature no shown layer marks is filtered out; it would be the
  // fallback.
  QJsonValue stroke = ui::css(fallback);
  if (not mapLayers.isEmpty()) {
    QJsonArray by_layer{QStringLiteral("case")};
    // A loop: two elements a layer, of two lists side by side.
    for (qsizetype i = 0; i < mapLayers.size(); ++i) {
      by_layer.push_back(QJsonArray{
          QStringLiteral("has"), project_map_layer_of(mapLayers[i]).property});
      by_layer.push_back(
          ui::css(i < colors.size() ? colors[i].value<QColor>() : fallback));
    }
    by_layer.push_back(ui::css(fallback));
    stroke = by_layer;
  }
  constexpr view::MarkerKind kind = view::MarkerKind::project;
  return QJsonObject{
      {QStringLiteral("circle-radius"), project_radius_expression()},
      {QStringLiteral("circle-color"), ui::css(Qt::transparent)},
      {QStringLiteral("circle-stroke-width"),
       circle_stroke_width_expression(kind)},
      {QStringLiteral("circle-stroke-color"), stroke},
  };
}

QJsonObject StationStyle::projectFillLayout(const QVariantList& mapLayers,
                                            bool imagery) const {
  return projectLayout(imagery ? mapLayers : QVariantList{});
}

QJsonObject StationStyle::projectFillPaint(const QColor& color) const {
  // As wide as the ring's inside, and half its stroke more, so that no ground
  // shows between the two.
  constexpr double under_the_ring = 1.0;
  return QJsonObject{
      {QStringLiteral("circle-radius"), project_radius_expression()},
      {QStringLiteral("circle-color"), ui::css(color)},
      {QStringLiteral("circle-stroke-width"), under_the_ring},
      {QStringLiteral("circle-stroke-color"), ui::css(color)},
  };
}

// NOLINTEND(readability-convert-member-functions-to-static)

}  // namespace mov::ui
