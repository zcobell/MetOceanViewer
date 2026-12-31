// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QColor>
#include <QLocale>
#include <QPageLayout>
#include <QSizeF>
#include <QString>
#include <functional>
#include <utility>

#include "mov/app/chart_picture.hpp"
#include "mov/app/image_page.hpp"
#include "mov/ui/chart/chart_painter.hpp"

class QPainter;

/// The files that a picture is painted into, whatever it is of.
namespace mov::ui {

/// Paints a picture with its corner at the painter's origin. False when it was
/// asked to stop, the picture unfinished.
using PaintPicture = std::function<bool(QPainter&)>;

/// A PNG of `size` device units on `surface`, opaque, with its resolution in
/// it (`scale` units per logical pixel), so that a document shows it at its
/// logical size. Any thread. app::export_cancelled() where `paint` stopped.
[[nodiscard]] app::ImageBytes png_bytes(QSizeF size, double scale,
                                        const QColor& surface,
                                        const PaintPicture& paint);
/// A PDF of one `page` in `scale` units per logical pixel: lines as paths,
/// texts as text in embedded fonts. GUI thread (app::PaintThread::gui).
/// app::export_cancelled() where `paint` stopped.
[[nodiscard]] app::ImageBytes pdf_bytes(const QString& title, double scale,
                                        const QPageLayout& page,
                                        const PaintPicture& paint);

/// A PDF's page: landscape, half an inch free around the picture with its own
/// margin. Letter in the territories that print on it (CLDR's list), else A4.
[[nodiscard]] QPageLayout pdf_page(const QLocale& locale);

/// What app::PageFor has of a file's kind alone.
struct Sheet {
  QSizeF size;
  double max_height;
  double dpi;
  app::PaintThread paint_on;
};
/// Of a PNG of so many logical pixels in height, all as wide.
[[nodiscard]] Sheet png_sheet(double height, double max_height);
[[nodiscard]] Sheet pdf_sheet(const QPageLayout& page);

template <class Picture, class Paint>
[[nodiscard]] app::PageFor<Picture> page_for(const Sheet& sheet,
                                             const PictureStyle& style,
                                             Paint paint) {
  return {.size = sheet.size,
          .max_height = sheet.max_height,
          .dpi = sheet.dpi,
          .line_widths = style.line_widths,
          .text_size =
              [faces = style.faces, scale = sheet.dpi / app::logical_dpi](
                  const QString& text, app::PictureFont font) {
                return picture_text_size(faces, scale, text, font);
              },
          .paint = std::move(paint),
          .paint_on = sheet.paint_on};
}

}  // namespace mov::ui
