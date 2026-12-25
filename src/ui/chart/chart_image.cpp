// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/chart/chart_image.hpp"

#include <QBuffer>
#include <QByteArray>
#include <QColor>
#include <QCoreApplication>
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
#include <cassert>
#include <cmath>
#include <cstddef>
#include <expected>
#include <utility>

#include "mov/app/chart_image.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/ui/chart/chart_painter.hpp"
#include "mov/view/export.hpp"

namespace mov::ui {

namespace {

/// chart_picture's logical pixels to the inch.
constexpr double logical_dpi = 96.0;
constexpr double inches_per_meter = 39.37007874015748;

constexpr double png_scale = 2.0;
constexpr double png_width = 960.0;
/// The height for one or two panes, and for each further one.
constexpr double png_height = 540.0;
constexpr double png_pane_height = 150.0;

constexpr int pdf_dpi = 300;
/// In points: with chart_picture's own margin, half an inch.
constexpr double pdf_margin = 24.0;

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
          .line_width = size("chartLineWidth"),
          .secondary_line_width = size("chartSecondaryLineWidth"),
          .dash = tokens.property("predictedDash").value<QList<double>>(),
          .min_dashed_swing = size("chartMinDashedSwing"),
          .point_size = size("chartPointSize"),
          .rule_width = size("chartRuleWidth"),
          .now_width = size("nowLineWidth"),
          .faces = {.family = QGuiApplication::font().family(),
                    .title_px = tokens.property("titleSize").toInt(),
                    .label_px = tokens.property("labelSize").toInt()}};
}

std::expected<QByteArray, app::ExportError> paint_png(
    const app::ChartPicture& picture, const PictureStyle& style,
    const core::StopToken& stop) {
  QImage image{picture.size.toSize(), QImage::Format_RGB32};
  if (image.isNull()) {
    return std::unexpected{app::ImageExportError::paint_begin_failed};
  }
  const int dots_per_meter = static_cast<int>(
      std::lround(picture.scale * logical_dpi * inches_per_meter));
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
  // Not ImperialUKSystem: the United Kingdom prints on A4.
  const bool letter = locale.measurementSystem() == QLocale::ImperialUSSystem;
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
      static_cast<int>(std::lround(picture.scale * logical_dpi)));
  writer.setPageLayout(page);
  writer.setTitle(picture.title);
  writer.setCreator(QStringLiteral("MetOceanViewer %1")
                        .arg(QCoreApplication::applicationVersion()));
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
  const auto page_of = [](const PictureStyle& style, QSizeF size, double dpi,
                          auto paint) {
    return app::ImagePage{.size = size,
                          .dpi = dpi,
                          .min_dashed_swing_px = style.min_dashed_swing,
                          .text_size =
                              [faces = style.faces, scale = dpi / logical_dpi](
                                  const QString& text, app::PictureFont font) {
                                return picture_text_size(faces, scale, text,
                                                         font);
                              },
                          .paint = std::move(paint)};
  };
  if (format == view::ImageFormat::png) {
    const double height =
        png_height +
        (panes > 2 ? png_pane_height * static_cast<double>(panes - 2) : 0.0);
    const PictureStyle style = picture_style(engine, PictureTheme::shown);
    return page_of(
        style, QSizeF{png_width, height} * png_scale, png_scale * logical_dpi,
        [style](const app::ChartPicture& picture, const core::StopToken& stop) {
          return paint_png(picture, style, stop);
        });
  }
  const PictureStyle style = picture_style(engine, PictureTheme::light);
  const QPageLayout page = pdf_page(locale);
  return page_of(style, page.paintRectPixels(pdf_dpi).size(), pdf_dpi,
                 [style, page](const app::ChartPicture& picture,
                               const core::StopToken& stop) {
                   return paint_pdf(picture, style, page, stop);
                 });
}

}  // namespace mov::ui
