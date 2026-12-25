// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QColor>
#include <QFont>
#include <QList>
#include <QPen>
#include <QSizeF>
#include <QString>

#include "mov/app/chart_picture.hpp"

class QPainter;

/// Paints a chart that is laid out already (app::ChartPicture) on an image or
/// a page (docs/chart-design.md §6.4, K13).
namespace mov::ui {

/// The typefaces of a picture's texts, as plain values: a QFont is made where
/// it is used, on whichever thread that is.
struct PictureFaces {
  QString family;
  int title_px;  ///< PictureFont::title, semibold
  int label_px;  ///< PictureFont::strong, semibold, and PictureFont::label
};

/// `font` at `scale` device units per logical pixel.
[[nodiscard]] QFont picture_font(const PictureFaces& faces,
                                 app::PictureFont font, double scale);
/// The box of `text` in it: its advance and its line's height.
[[nodiscard]] QSizeF picture_text_size(const PictureFaces& faces, double scale,
                                       const QString& text,
                                       app::PictureFont font);

/// How a picture looks: a theme's ChartPalette and the chart's sizes in Tokens,
/// in logical pixels.
struct PictureStyle {
  QColor surface;
  QColor text_primary;
  QColor text_secondary;
  QColor grid;
  QColor axis;
  /// By view::SeriesColor, and by view::CompareSlot.
  QList<QColor> series_colors;
  QList<QColor> compare_slots;
  /// The observed series' line, and the others'.
  double line_width;
  double secondary_line_width;
  /// Of a predicted line, in line widths.
  QList<double> dash;
  double min_dashed_swing;
  double point_size;
  double rule_width;
  double now_width;
  PictureFaces faces;
};

/// Paints pictures in one style. Every color is opaque and nothing is blended,
/// so a PDF has no transparency.
class ChartPainter {
 public:
  explicit ChartPainter(PictureStyle style);

  /// Paints `picture` with its corner at the painter's origin. The background
  /// is the caller's.
  void paint(QPainter& painter, const app::ChartPicture& picture) const;

 private:
  void rule(QPainter& painter, const app::PictureRule& rule,
            double scale) const;
  void swatch(QPainter& painter, const app::PictureSwatch& swatch,
              double scale) const;
  [[nodiscard]] QPen line_pen(const app::ChartColor& color, bool observed,
                              bool dashed, double scale) const;
  void curves(QPainter& painter, const app::PictureCurves& curves,
              double scale) const;
  void text(QPainter& painter, const app::PictureText& text,
            double scale) const;
  [[nodiscard]] QColor color_of(app::PictureInk ink) const;
  [[nodiscard]] QColor color_of(const app::ChartColor& color) const;

  PictureStyle style_;
};

}  // namespace mov::ui
