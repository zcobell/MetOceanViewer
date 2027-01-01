// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/chart/chart_painter.hpp"

#include <QBrush>
#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QLineF>
#include <QList>
#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <algorithm>
#include <cmath>
#include <utility>
#include <variant>

#include "mov/app/chart_color.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/letter_column.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/palette.hpp"
#include "mov/view/series_display.hpp"

namespace mov::ui {

namespace {

/// The most points of one stroke. The raster engine takes a stroke's crossings
/// with itself together: a year of tides took 5 s in one. docs/chart-design.md
/// §6.4 has the times in these.
constexpr qsizetype stroke_points = 8;

/// Whether the segment is so near the vertical that a line of its kind needs
/// no joins: where two such meet, the ends of their strokes lie on each other
/// to a fraction of a pixel.
[[nodiscard]] bool upright(QPointF from, QPointF to) {
  constexpr double least_slope = 8.0;
  const QPointF step = to - from;
  return std::abs(step.y()) > least_slope * std::abs(step.x());
}

/// `from` to `to`, half a pixel longer at either end: the raster engine rounds
/// the ends of a line drawn by itself, which can cost a peak its top row and
/// leave a speck between two lines.
[[nodiscard]] QLineF longer(QPointF from, QPointF to) {
  constexpr double more = 0.5;
  const QPointF step = to - from;
  const double length = std::hypot(step.x(), step.y());
  // Never 0: the segment is upright.
  const QPointF end = step * (more / length);
  return {from - end, to + end};
}

/// Strokes `line` on pixels: in pieces of a few segments, each with a segment
/// more at either end, so that every bend is joined. The colors are opaque, so
/// what is painted twice shows only in the smoothed pixels at the edge, a
/// little darker. Where the line is all but vertical, as it is wherever it
/// swings several times within a pixel's width, the segments are drawn one by
/// one, unjoined, which the raster engine has a much quicker way for. False
/// when `stop` ended it.
[[nodiscard]] bool stroke_pixels(QPainter& painter, const QList<QPointF>& line,
                                 const core::StopToken& stop) {
  constexpr qsizetype most_upright = 64;
  const qsizetype last = line.size() - 1;
  QList<QLineF> segments;
  segments.reserve(most_upright);
  for (qsizetype from = 0; from < last;) {
    if (stop.stop_requested()) {
      return false;
    }
    const bool single = upright(line[from], line[from + 1]);
    const qsizetype end =
        std::min(last, from + (single ? most_upright : stroke_points));
    qsizetype to = from + 1;
    while (to < end and upright(line[to], line[to + 1]) == single) {
      ++to;
    }
    if (single) {
      segments.clear();
      for (qsizetype i = from; i < to; ++i) {
        segments.append(longer(line[i], line[i + 1]));
      }
      painter.drawLines(segments);
    } else {
      const qsizetype first = std::max(from - 1, qsizetype{0});
      painter.drawPolyline(
          line.constData() + first,
          static_cast<int>(std::min(to + 1, last) - first + 1));
    }
    from = to;
  }
  return true;
}

/// Strokes `line` on a page, in pieces too, for the reader's raster engine. Its
/// points are at quarters of a dot, 0.06 pt apart: the numbers of a path are
/// most of the file and of the time to write it.
void stroke_page(QPainter& painter, QList<QPointF> line) {
  constexpr qsizetype most = 16;
  constexpr double steps = 4.0;
  for (QPointF& point : line) {
    point = {std::round(point.x() * steps) / steps,
             std::round(point.y() * steps) / steps};
  }
  for (qsizetype from = 0;; from += most - 2) {
    const qsizetype count = std::min(most, line.size() - from);
    painter.drawPolyline(line.constData() + from, static_cast<int>(count));
    if (from + count >= line.size()) {
      return;
    }
  }
}

}  // namespace

namespace {

[[nodiscard]] QFont font_of(const QString& family, int size,
                            QFont::Weight weight, double scale) {
  QFont out{family};
  out.setPixelSize(std::max(1, static_cast<int>(std::lround(size * scale))));
  out.setWeight(weight);
  // A page is laid out in these metrics and then drawn at another resolution.
  out.setHintingPreference(QFont::PreferNoHinting);
  // Inter sets the ":" of "06:00" and a "-" before a digit in glyphs of their
  // own, for which a PDF has no character: copied and searched, they are gone.
  out.setFeature("calt", 0);
  return out;
}

}  // namespace

QFont picture_font(const PictureFaces& faces, app::PictureFont font,
                   double scale) {
  return font_of(
      faces.family,
      font == app::PictureFont::title ? faces.title_px : faces.label_px,
      font == app::PictureFont::label ? QFont::Normal : QFont::DemiBold, scale);
}

QSizeF picture_text_size(const PictureFaces& faces, double scale,
                         const QString& text, app::PictureFont font) {
  const QFontMetricsF metrics{picture_font(faces, font, scale)};
  return {metrics.horizontalAdvance(text), metrics.height()};
}

QColor ink_color(const PictureStyle& style, app::PictureInk ink) {
  switch (ink) {
    case app::PictureInk::text_primary:
      return style.text_primary;
    case app::PictureInk::text_secondary:
    case app::PictureInk::now:
      return style.text_secondary;
    case app::PictureInk::grid:
      return style.grid;
    case app::PictureInk::axis:
      break;
  }
  return style.axis;
}

ChartPainter::ChartPainter(PictureStyle style, PictureMedium medium)
    : style_{std::move(style)}, medium_{medium} {}

bool ChartPainter::paint(QPainter& painter, const app::ChartPicture& picture,
                         const core::StopToken& stop) const {
  const double scale = picture.scale;
  painter.save();
  // Straight lines along the pixels, crisp.
  painter.setRenderHint(QPainter::Antialiasing, false);
  for (const app::PictureRule& r : picture.rules) {
    paint_rule(painter, r, style_, scale);
  }
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setRenderHint(QPainter::TextAntialiasing);
  for (const app::PicturePane& pane : picture.panes) {
    painter.save();
    painter.setClipRect(pane.plot);
    for (const app::PictureCurves& series : pane.series) {
      if (not curves(painter, series, scale, stop)) {
        painter.restore();
        painter.restore();
        return false;
      }
    }
    painter.restore();
  }
  for (const app::PictureLetter& l : picture.letters) {
    letter(painter, l, scale);
  }
  for (const app::PictureSwatch& s : picture.legend) {
    swatch(painter, s, scale);
  }
  for (const app::PictureText& t : picture.texts) {
    paint_text(painter, t, style_, scale);
  }
  painter.restore();
  return true;
}

void paint_rule(QPainter& painter, const app::PictureRule& rule,
                const PictureStyle& style, double scale) {
  const double width =
      rule.ink == app::PictureInk::now ? style.now_width : style.rule_width;
  painter.setPen(QPen{ink_color(style, rule.ink), width * scale, Qt::SolidLine,
                      Qt::FlatCap});
  painter.drawLine(rule.line);
}

QPen ChartPainter::line_pen(const app::ChartColor& color, bool observed,
                            view::LinePattern pattern, double scale) const {
  // As LineLayer.qml strokes them.
  QPen pen{color_of(color),
           scale * (observed ? style_.line_widths.observed
                             : style_.line_widths.other),
           Qt::SolidLine, Qt::FlatCap, Qt::BevelJoin};
  if (const auto dash = view::dash_of(pattern)) {
    pen.setDashPattern({dash->dash, dash->gap});
  }
  return pen;
}

void ChartPainter::letter(QPainter& painter, const app::PictureLetter& letter,
                          double scale) const {
  const QColor color = color_of(letter.color);
  if (letter.leader) {
    painter.setPen(
        QPen{color, style_.rule_width * scale, Qt::SolidLine, Qt::FlatCap});
    painter.drawLine(*letter.leader);
  }
  const double radius = scale * view::letter_disc_px / 2.0;
  painter.setPen(Qt::NoPen);
  painter.setBrush(color);
  painter.drawEllipse(letter.center, radius, radius);
  const QFont font = font_of(style_.faces.family, style_.faces.letter_px,
                             QFont::DemiBold, scale);
  const QFontMetricsF metrics{font};
  const QString text = letter.color.letter();
  painter.setFont(font);
  painter.setPen(style_.letter);
  // A capital stands on the baseline: its middle is the disc's.
  painter.drawText(
      letter.center + QPointF{-metrics.horizontalAdvance(text) / 2.0,
                              metrics.capHeight() / 2.0},
      text);
}

void ChartPainter::swatch(QPainter& painter, const app::PictureSwatch& swatch,
                          double scale) const {
  using Shape = app::PictureSwatch::Shape;
  if (swatch.shape == Shape::block) {
    painter.fillRect(swatch.box, color_of(swatch.color));
    return;
  }
  QPen pen = line_pen(swatch.color, swatch.observed, swatch.pattern, scale);
  if (const auto dash = view::dash_of(swatch.pattern)) {
    // At least two dashes, or it would look like a shorter solid line.
    const double two = pen.widthF() * (dash->period() + dash->dash);
    const double fit = std::min(1.0, swatch.box.width() / two);
    pen.setDashPattern({fit * dash->dash, fit * dash->gap});
  }
  painter.setPen(pen);
  const double middle = swatch.box.center().y();
  painter.drawLine(
      QLineF{swatch.box.left(), middle, swatch.box.right(), middle});
}

bool ChartPainter::curves(QPainter& painter, const app::PictureCurves& curves,
                          double scale, const core::StopToken& stop) const {
  const bool dashed = curves.pattern != view::LinePattern::solid;
  painter.setPen(
      line_pen(curves.color, curves.observed, curves.pattern, scale));
  painter.setBrush(Qt::NoBrush);
  for (const QList<QPointF>& line : curves.lines) {
    if (stop.stop_requested()) {
      return false;
    }
    if (medium_ == PictureMedium::page and not dashed) {
      stroke_page(painter, line);
    } else if (dashed) {
      // One stroke, since each would begin the pattern anew. Its cost is small:
      // a line is in dashes only while it swings slowly (view::drawn_pattern).
      painter.drawPolyline(line);
    } else if (not stroke_pixels(painter, line, stop)) {
      return false;
    }
  }
  painter.setPen(Qt::NoPen);
  painter.setBrush(color_of(curves.color));
  const double radius = scale * style_.point_size / 2.0;
  for (const QPointF& point : curves.markers) {
    painter.drawEllipse(point, radius, radius);
  }
  return true;
}

void paint_text(QPainter& painter, const app::PictureText& text,
                const PictureStyle& style, double scale) {
  using Align = app::PictureText::Align;
  const QFont font = picture_font(style.faces, text.font, scale);
  const QFontMetricsF metrics{font};
  const double width = metrics.horizontalAdvance(text.text);
  const double before = text.align == Align::left    ? 0.0
                        : text.align == Align::right ? width
                                                     : width / 2.0;
  const double top = text.at.y() - (metrics.height() / 2.0);
  painter.setFont(font);
  painter.setPen(ink_color(style, text.ink));
  painter.drawText(QPointF{text.at.x() - before, top + metrics.ascent()},
                   text.text);
}

QColor ChartPainter::color_of(const app::ChartColor& color) const {
  return std::visit(
      core::Overloaded{[this](view::SeriesColor c) {
                         return style_.series_colors.value(c.index);
                       },
                       [this](view::CompareSlot s) {
                         return style_.compare_slots.value(
                             static_cast<qsizetype>(s.index()));
                       },
                       [this](const view::LayerColor& layer) {
                         return std::visit(
                             core::Overloaded{
                                 [this](view::PaletteSlot s) {
                                   return style_.project_palette.value(
                                       static_cast<qsizetype>(s.index()));
                                 },
                                 [](view::OwnColor own) {
                                   return QColor{own.red, own.green, own.blue};
                                 }},
                             layer);
                       }},
      color.kind());
}

}  // namespace mov::ui
