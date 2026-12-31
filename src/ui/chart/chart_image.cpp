// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/chart/chart_image.hpp"

#include <QBuffer>
#include <QByteArray>
#include <QColor>
#include <QFont>
#include <QGuiApplication>
#include <QIODevice>
#include <QImage>
#include <QJSValue>
#include <QList>
#include <QLocale>
#include <QMarginsF>
#include <QObject>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QQmlEngine>
#include <QSize>
#include <QSizeF>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <expected>
#include <utility>

#include "mov/app/chart_picture.hpp"
#include "mov/app/image_page.hpp"
#include "mov/ui/chart/chart_painter.hpp"
#include "mov/view/export.hpp"

namespace mov::ui {

namespace {

constexpr double inches_per_meter = 39.37007874015748;

constexpr double png_scale = 2.0;
/// Wide enough for a title and a legend, which the panel's chart (472) is not,
/// and the same on every screen.
constexpr double png_width = 960.0;
/// 16 to 9 for one or two panes, a slide's shape, and for each further pane
/// what keeps it legible.
constexpr double png_height = 540.0;
constexpr double png_pane_height = 150.0;
/// The most, for some 50 panes. Past 17,476 Qt's own reader would refuse the
/// file: 256 MB in memory (QImageReader::allocationLimit).
constexpr double png_max_height = 8192.0;

constexpr int pdf_dpi = 300;
constexpr double points_per_inch = 72.0;
/// In points: what the picture's own margin lacks of half an inch.
constexpr double pdf_margin =
    (0.5 - (app::picture_margin_px / app::logical_dpi)) * points_per_inch;

/// The territories that print on US Letter: Unicode CLDR 48,
/// common/supplemental/supplementalData.xml, <paperSize type="US-Letter">. All
/// others print on A4.
constexpr std::array letter_territories{
    QLocale::Belize,       QLocale::Canada,     QLocale::Chile,
    QLocale::Colombia,     QLocale::CostaRica,  QLocale::Guatemala,
    QLocale::Mexico,       QLocale::Nicaragua,  QLocale::Panama,
    QLocale::Philippines,  QLocale::PuertoRico, QLocale::ElSalvador,
    QLocale::UnitedStates, QLocale::Venezuela};

[[nodiscard]] QColor color(const QObject& palette, const char* name) {
  return palette.property(name).value<QColor>();
}
[[nodiscard]] QList<QColor> colors(const QObject& palette, const char* name) {
  return palette.property(name).value<QList<QColor>>();
}

}  // namespace

PictureStyle picture_style(QQmlEngine& engine, PictureTheme theme) {
  const auto tokens_js = engine.singletonInstance<QJSValue>(
      QStringLiteral("MetOceanViewer.Design"), QStringLiteral("Tokens"));
  assert(tokens_js.isQObject());
  const QObject& tokens = *tokens_js.toQObject();
  const bool dark =
      theme == PictureTheme::shown and tokens.property("dark").toBool();
  const QObject* const chosen =
      tokens_js.property(QStringLiteral("palette"))
          .callWithInstance(tokens_js,
                            {dark, tokens.property("highContrast").toBool()})
          .toQObject();
  assert(chosen != nullptr);
  const QObject& palette = *chosen;
  // A layer's line is of the color that its markers have on the map.
  const QObject* const map = tokens_js.property(QStringLiteral("mapPalette"))
                                 .callWithInstance(tokens_js, {dark})
                                 .toQObject();
  assert(map != nullptr);
  const auto size = [&tokens](const char* name) {
    return tokens.property(name).toDouble();
  };
  return {.surface = color(palette, "surface"),
          .text_primary = color(palette, "textPrimary"),
          .text_secondary = color(palette, "textSecondary"),
          .grid = color(palette, "gridLine"),
          .axis = color(palette, "axisLine"),
          .series_colors = colors(palette, "seriesColors"),
          .compare_slots = colors(palette, "compareSlots"),
          .project_palette = colors(*map, "projectPalette"),
          .letter = color(palette, "compareSlotText"),
          .line_widths = {.observed = size("chartLineWidth"),
                          .other = size("chartSecondaryLineWidth")},
          .point_size = size("chartPointSize"),
          .rule_width = size("chartRuleWidth"),
          .now_width = size("nowLineWidth"),
          .faces = {.family = QGuiApplication::font().family(),
                    .title_px = tokens.property("titleSize").toInt(),
                    .label_px = tokens.property("labelSize").toInt(),
                    .letter_px = tokens.property("overlineSize").toInt()}};
}

std::expected<QByteArray, app::ExportError> paint_png(
    const app::ChartPicture& picture, const PictureStyle& style,
    const core::StopToken& stop) {
  QImage image{picture.size.toSize(), QImage::Format_RGB32};
  if (image.isNull()) {
    return std::unexpected{app::ImageExportError::paint_begin_failed};
  }
  const int dots_per_meter = static_cast<int>(
      std::lround(picture.scale * app::logical_dpi * inches_per_meter));
  image.setDotsPerMeterX(dots_per_meter);
  image.setDotsPerMeterY(dots_per_meter);
  image.fill(style.surface);
  {
    QPainter painter;
    if (not painter.begin(&image)) {
      return std::unexpected{app::ImageExportError::paint_begin_failed};
    }
    if (not ChartPainter{style, PictureMedium::pixels}.paint(painter, picture,
                                                             stop)) {
      return std::unexpected{app::export_cancelled()};
    }
  }
  QByteArray bytes;
  QBuffer buffer{&bytes};
  if (not buffer.open(QIODevice::WriteOnly) or not image.save(&buffer, "PNG")) {
    return std::unexpected{app::ImageExportError::encode_failed};
  }
  return bytes;
}

QPageLayout pdf_page(const QLocale& locale) {
  const bool letter =
      std::ranges::contains(letter_territories, locale.territory());
  return {QPageSize{letter ? QPageSize::Letter : QPageSize::A4},
          QPageLayout::Landscape,
          QMarginsF{pdf_margin, pdf_margin, pdf_margin, pdf_margin},
          QPageLayout::Point};
}

std::expected<QByteArray, app::ExportError> paint_pdf(
    const app::ChartPicture& picture, const PictureStyle& style,
    const QPageLayout& page, const core::StopToken& stop) {
  QByteArray bytes;
  QBuffer buffer{&bytes};
  if (not buffer.open(QIODevice::WriteOnly)) {
    return std::unexpected{app::ImageExportError::encode_failed};
  }
  QPdfWriter writer{&buffer};
  writer.setResolution(
      static_cast<int>(std::lround(picture.scale * app::logical_dpi)));
  writer.setPageLayout(page);
  writer.setTitle(picture.title);
  writer.setCreator(app::made_by());
  QPainter painter;
  if (not painter.begin(&writer)) {
    return std::unexpected{app::ImageExportError::paint_begin_failed};
  }
  if (not ChartPainter{style, PictureMedium::page}.paint(painter, picture,
                                                         stop)) {
    return std::unexpected{app::export_cancelled()};
  }
  if (not painter.end()) {
    return std::unexpected{app::ImageExportError::encode_failed};
  }
  return bytes;
}

app::ImagePage image_page(QQmlEngine& engine, view::ImageFormat format,
                          std::size_t panes, const QLocale& locale) {
  const auto page_of = [](const PictureStyle& style, QSizeF size,
                          double max_height, double dpi,
                          app::PaintThread paint_on, auto paint) {
    return app::ImagePage{
        .size = size,
        .max_height = max_height,
        .dpi = dpi,
        .line_widths = style.line_widths,
        .text_size =
            [faces = style.faces, scale = dpi / app::logical_dpi](
                const QString& text, app::PictureFont font) {
              return picture_text_size(faces, scale, text, font);
            },
        .paint = std::move(paint),
        .paint_on = paint_on};
  };
  if (format == view::ImageFormat::png) {
    const double further =
        panes > 2 ? png_pane_height * static_cast<double>(panes - 2) : 0.0;
    const double height = std::min(png_height + further, png_max_height);
    const PictureStyle style = picture_style(engine, PictureTheme::shown);
    return page_of(
        style, QSizeF{png_width, height} * png_scale,
        png_max_height * png_scale, png_scale * app::logical_dpi,
        app::PaintThread::pool,
        [style](const app::ChartPicture& picture, const core::StopToken& stop) {
          return paint_png(picture, style, stop);
        });
  }
  const PictureStyle style = picture_style(engine, PictureTheme::light);
  const QPageLayout page = pdf_page(locale);
  const QSizeF size = page.paintRectPixels(pdf_dpi).size();
  return page_of(style, size, size.height(), pdf_dpi, app::PaintThread::gui,
                 [style, page](const app::ChartPicture& picture,
                               const core::StopToken& stop) {
                   return paint_pdf(picture, style, page, stop);
                 });
}

}  // namespace mov::ui
