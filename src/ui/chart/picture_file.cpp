// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/chart/picture_file.hpp"

#include <QBuffer>
#include <QByteArray>
#include <QColor>
#include <QIODevice>
#include <QImage>
#include <QLocale>
#include <QMarginsF>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSizeF>
#include <QString>
#include <algorithm>
#include <array>
#include <cmath>
#include <expected>

#include "mov/app/chart_picture.hpp"
#include "mov/app/image_page.hpp"
#include "mov/app/write_error.hpp"

namespace mov::ui {

namespace {

constexpr double inches_per_meter = 39.37007874015748;

constexpr double png_scale = 2.0;
/// Wide enough for a title and a legend, which the panel's chart (472) is not,
/// and the same on every screen.
constexpr double png_width = 960.0;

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

}  // namespace

app::ImageBytes png_bytes(QSizeF size, double scale, const QColor& surface,
                          const PaintPicture& paint) {
  QImage image{size.toSize(), QImage::Format_RGB32};
  if (image.isNull()) {
    return std::unexpected{app::ImageExportError::paint_begin_failed};
  }
  const int dots_per_meter = static_cast<int>(
      std::lround(scale * app::logical_dpi * inches_per_meter));
  image.setDotsPerMeterX(dots_per_meter);
  image.setDotsPerMeterY(dots_per_meter);
  image.fill(surface);
  {
    QPainter painter;
    if (not painter.begin(&image)) {
      return std::unexpected{app::ImageExportError::paint_begin_failed};
    }
    if (not paint(painter)) {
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

app::ImageBytes pdf_bytes(const QString& title, double scale,
                          const QPageLayout& page, const PaintPicture& paint) {
  QByteArray bytes;
  QBuffer buffer{&bytes};
  if (not buffer.open(QIODevice::WriteOnly)) {
    return std::unexpected{app::ImageExportError::encode_failed};
  }
  QPdfWriter writer{&buffer};
  writer.setResolution(static_cast<int>(std::lround(scale * app::logical_dpi)));
  writer.setPageLayout(page);
  writer.setTitle(title);
  writer.setCreator(app::made_by());
  QPainter painter;
  if (not painter.begin(&writer)) {
    return std::unexpected{app::ImageExportError::paint_begin_failed};
  }
  if (not paint(painter)) {
    return std::unexpected{app::export_cancelled()};
  }
  if (not painter.end()) {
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

Sheet png_sheet(double height, double max_height) {
  return {.size = QSizeF{png_width, height} * png_scale,
          .max_height = max_height * png_scale,
          .dpi = png_scale * app::logical_dpi,
          .paint_on = app::PaintThread::pool};
}

Sheet pdf_sheet(const QPageLayout& page) {
  const QSizeF size = page.paintRectPixels(pdf_dpi).size();
  return {.size = size,
          .max_height = size.height(),
          .dpi = pdf_dpi,
          .paint_on = app::PaintThread::gui};
}

}  // namespace mov::ui
