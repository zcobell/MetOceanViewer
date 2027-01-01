// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QColor>
#include <QFont>
#include <QList>
#include <QPen>
#include <QSizeF>
#include <QString>
#include <cstdint>

#include "mov/app/chart_picture.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/line_style.hpp"

class QPainter;

/// Paints a chart that is laid out already (app::ChartPicture) on an image or
/// a page (docs/chart-design.md §6.4, K13).
namespace mov::ui {

/// The typefaces of a picture's texts, as plain values: a QFont is made where
/// it is used, on whichever thread that is.
struct PictureFaces {
  QString family;
  int title_px;   ///< PictureFont::title, semibold
  int label_px;   ///< PictureFont::strong, semibold, and PictureFont::label
  int letter_px;  ///< a station's letter on its disc, semibold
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
  /// By view::PaletteSlot, for the runs that are compared.
  QList<QColor> project_palette;
  /// A station's letter, on its slot's color.
  QColor letter;
  view::LineWidths line_widths;
  double point_size;
  double rule_width;
  double now_width;
  PictureFaces faces;
};

/// What every picture has, a chart's or a plot's, in `style` at `scale` device
/// units per logical pixel.
[[nodiscard]] QColor ink_color(const PictureStyle& style, app::PictureInk ink);
void paint_rule(QPainter& painter, const app::PictureRule& rule,
                const PictureStyle& style, double scale);
void paint_text(QPainter& painter, const app::PictureText& text,
                const PictureStyle& style, double scale);

/// What a picture is painted on. The curves are the same to the eye; how they
/// are stroked differs (chart_painter.cpp).
enum class PictureMedium : std::uint8_t {
  pixels,  ///< QImage: in the strokes its raster engine is quick with
  page,    ///< QPdfWriter: as paths of short numbers
};

/// Paints pictures in one style on one medium. Every color is opaque and
/// nothing is blended, so a PDF has no transparency.
class ChartPainter {
 public:
  ChartPainter(PictureStyle style, PictureMedium medium);

  /// Paints `picture` with its corner at the painter's origin. The background
  /// is the caller's. False when `stop` ended it, the picture unfinished: it is
  /// asked every few strokes of the curves.
  [[nodiscard]] bool paint(QPainter& painter, const app::ChartPicture& picture,
                           const core::StopToken& stop) const;

 private:
  void letter(QPainter& painter, const app::PictureLetter& letter,
              double scale) const;
  void swatch(QPainter& painter, const app::PictureSwatch& swatch,
              double scale) const;
  [[nodiscard]] QPen line_pen(const app::ChartColor& color, bool observed,
                              view::LinePattern pattern, double scale) const;
  [[nodiscard]] bool curves(QPainter& painter, const app::PictureCurves& curves,
                            double scale, const core::StopToken& stop) const;
  [[nodiscard]] QColor color_of(const app::ChartColor& color) const;

  PictureStyle style_;
  PictureMedium medium_;
};

}  // namespace mov::ui
