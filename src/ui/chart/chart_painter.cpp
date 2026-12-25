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

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_picture.hpp"

namespace mov::ui {

namespace {

/// The most points of one stroke. The raster engine takes a stroke's crossings
/// with itself together: a year of tides took 5 s in one, and 0.2 s in these.
constexpr qsizetype stroke_points = 16;

/// Strokes `line` in pieces of `most` points. Each begins with the last segment
/// of the one before, so that every bend is joined; the colors are opaque, so
/// what is painted twice does not show.
void stroke(QPainter& painter, const QList<QPointF>& line, qsizetype most) {
  qsizetype from = 0;
  for (;;) {
    const qsizetype count = std::min(most, line.size() - from);
    painter.drawPolyline(line.constData() + from, static_cast<int>(count));
    if (from + count >= line.size()) {
      return;
    }
    from += count - 2;
  }
}

}  // namespace

QFont picture_font(const PictureFaces& faces, app::PictureFont font,
                   double scale) {
  const int size =
      font == app::PictureFont::title ? faces.title_px : faces.label_px;
  QFont out{faces.family};
  out.setPixelSize(std::max(1, static_cast<int>(std::lround(size * scale))));
  out.setWeight(font == app::PictureFont::label ? QFont::Normal
                                                : QFont::DemiBold);
  // A page is laid out in these metrics and then drawn at another resolution.
  out.setHintingPreference(QFont::PreferNoHinting);
  // Inter sets the ":" of "06:00" and a "-" before a digit in glyphs of their
  // own, for which a PDF has no character: copied and searched, they are gone.
  out.setFeature("calt", 0);
  return out;
}

QSizeF picture_text_size(const PictureFaces& faces, double scale,
                         const QString& text, app::PictureFont font) {
  const QFontMetricsF metrics{picture_font(faces, font, scale)};
  return {metrics.horizontalAdvance(text), metrics.height()};
}

ChartPainter::ChartPainter(PictureStyle style) : style_{std::move(style)} {}

void ChartPainter::paint(QPainter& painter,
                         const app::ChartPicture& picture) const {
  const double scale = picture.scale;
  painter.save();
  // Straight lines along the pixels, crisp.
  painter.setRenderHint(QPainter::Antialiasing, false);
  for (const app::PictureRule& r : picture.rules) {
    rule(painter, r, scale);
  }
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setRenderHint(QPainter::TextAntialiasing);
  for (const app::PicturePane& pane : picture.panes) {
    painter.save();
    painter.setClipRect(pane.plot);
    for (const app::PictureCurves& series : pane.series) {
      curves(painter, series, scale);
    }
    painter.restore();
  }
  for (const app::PictureSwatch& s : picture.legend) {
    swatch(painter, s, scale);
  }
  for (const app::PictureText& t : picture.texts) {
    text(painter, t, scale);
  }
  painter.restore();
}

void ChartPainter::rule(QPainter& painter, const app::PictureRule& rule,
                        double scale) const {
  const double width =
      rule.ink == app::PictureInk::now ? style_.now_width : style_.rule_width;
  painter.setPen(
      QPen{color_of(rule.ink), width * scale, Qt::SolidLine, Qt::FlatCap});
  painter.drawLine(rule.line);
}

QPen ChartPainter::line_pen(const app::ChartColor& color, bool observed,
                            bool dashed, double scale) const {
  // As LineLayer.qml strokes them.
  QPen pen{color_of(color),
           scale * (observed ? style_.line_width : style_.secondary_line_width),
           Qt::SolidLine, Qt::FlatCap, Qt::BevelJoin};
  if (dashed) {
    pen.setDashPattern(style_.dash);
  }
  return pen;
}

void ChartPainter::swatch(QPainter& painter, const app::PictureSwatch& swatch,
                          double scale) const {
  using Shape = app::PictureSwatch::Shape;
  if (swatch.shape == Shape::block) {
    painter.fillRect(swatch.box, color_of(swatch.color));
    return;
  }
  painter.setPen(line_pen(swatch.color, swatch.observed,
                          swatch.shape == Shape::dashes, scale));
  const double middle = swatch.box.center().y();
  painter.drawLine(
      QLineF{swatch.box.left(), middle, swatch.box.right(), middle});
}

void ChartPainter::curves(QPainter& painter, const app::PictureCurves& curves,
                          double scale) const {
  painter.setPen(line_pen(curves.color, curves.observed, curves.dashed, scale));
  painter.setBrush(Qt::NoBrush);
  for (const QList<QPointF>& line : curves.lines) {
    stroke(painter, line, curves.dashed ? line.size() : stroke_points);
  }
  painter.setPen(Qt::NoPen);
  painter.setBrush(color_of(curves.color));
  const double radius = scale * style_.point_size / 2.0;
  for (const QPointF& point : curves.markers) {
    painter.drawEllipse(point, radius, radius);
  }
}

void ChartPainter::text(QPainter& painter, const app::PictureText& text,
                        double scale) const {
  using Align = app::PictureText::Align;
  const QFont font = picture_font(style_.faces, text.font, scale);
  const QFontMetricsF metrics{font};
  const double width = metrics.horizontalAdvance(text.text);
  const double before = text.align == Align::left    ? 0.0
                        : text.align == Align::right ? width
                                                     : width / 2.0;
  const double top = text.at.y() - (metrics.height() / 2.0);
  painter.setFont(font);
  painter.setPen(color_of(text.ink));
  painter.drawText(QPointF{text.at.x() - before, top + metrics.ascent()},
                   text.text);
}

QColor ChartPainter::color_of(app::PictureInk ink) const {
  switch (ink) {
    case app::PictureInk::text_primary:
      return style_.text_primary;
    case app::PictureInk::text_secondary:
    case app::PictureInk::now:
      return style_.text_secondary;
    case app::PictureInk::grid:
      return style_.grid;
    case app::PictureInk::axis:
      break;
  }
  return style_.axis;
}

QColor ChartPainter::color_of(const app::ChartColor& color) const {
  const QList<QColor>& colors = app::letter_of(color).isEmpty()
                                    ? style_.series_colors
                                    : style_.compare_slots;
  return colors.value(app::swatch_of(color));
}

}  // namespace mov::ui
