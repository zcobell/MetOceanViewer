// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/chart/plot_painter.hpp"

#include <QBrush>
#include <QColor>
#include <QList>
#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>
#include <QtCore/QtTypes>
#include <algorithm>
#include <optional>

#include "mov/app/hwm_legend.hpp"
#include "mov/app/plot_picture.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/ui/chart/chart_painter.hpp"
#include "mov/ui/chart/disc_look.hpp"

namespace mov::ui {

namespace {

/// The pen of a line of the plot.
[[nodiscard]] QPen line_pen(app::PlotLine::Kind kind, const PlotStyle& style,
                            double scale) {
  using Kind = app::PlotLine::Kind;
  switch (kind) {
    case Kind::agreement:
      return {style.picture.text_secondary,
              scale * style.picture.line_widths.other, Qt::SolidLine,
              Qt::FlatCap};
    case Kind::regression:
      return {style.accent, scale * style.picture.line_widths.observed,
              Qt::SolidLine, Qt::FlatCap};
    case Kind::band_limit:
      break;
  }
  QPen pen{style.accent, scale * style.band_line_width, Qt::SolidLine,
           Qt::FlatCap};
  pen.setDashPattern(style.band_dashes);
  return pen;
}

/// Filled circles of `radius`, as points of a round pen: one path in a PDF
/// however many they are.
[[nodiscard]] bool circles(QPainter& painter, const QList<QPointF>& centers,
                           double radius, const QColor& color,
                           const core::StopToken& stop) {
  constexpr qsizetype at_once = 4096;
  painter.setPen(QPen{color, 2.0 * radius, Qt::SolidLine, Qt::RoundCap});
  for (qsizetype from = 0; from < centers.size(); from += at_once) {
    if (stop.stop_requested()) {
      return false;
    }
    painter.drawPoints(
        centers.constData() + from,
        static_cast<int>(std::min(at_once, centers.size() - from)));
  }
  return true;
}

/// The edges are under all fills: in a crowd they would cover the colors.
[[nodiscard]] bool discs(QPainter& painter, const app::PlotDiscs& of,
                         const PlotStyle& style, double scale,
                         const core::StopToken& stop) {
  const std::optional<DiscLook> look = look_of(of.hwm_class, style.discs);
  return not look or (circles(painter, of.centers, scale * look->radius,
                              look->edge, stop) and
                      circles(painter, of.centers, scale * look->fill_radius(),
                              look->fill, stop));
}

void bar(QPainter& painter, const app::PlotBar& of, const PlotStyle& style,
         double scale) {
  const std::optional<DiscLook> look = look_of(of.hwm_class, style.discs);
  if (not look) {
    return;
  }
  const double edge = scale * look->edge_width;
  // Its edge is inside its box.
  const QRectF box =
      of.box.adjusted(edge / 2.0, edge / 2.0, -edge / 2.0, -edge / 2.0);
  painter.setPen(QPen{look->edge, edge});
  painter.setBrush(look->fill);
  painter.drawRoundedRect(box, box.height() / 2.0, box.height() / 2.0);
}

}  // namespace

bool paint_plot(QPainter& painter, const app::PlotPicture& picture,
                const PlotStyle& style, const core::StopToken& stop) {
  const double scale = picture.scale;
  painter.save();
  painter.setPen(Qt::NoPen);
  painter.setBrush(style.band);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setRenderHint(QPainter::TextAntialiasing);
  for (const QList<QPointF>& band : picture.bands) {
    painter.drawPolygon(QPolygonF{band});
  }
  // Straight lines along the pixels, crisp.
  painter.setRenderHint(QPainter::Antialiasing, false);
  for (const app::PictureRule& rule : picture.rules) {
    paint_rule(painter, rule, style.picture, scale);
  }
  painter.setRenderHint(QPainter::Antialiasing);
  for (const app::PlotLine& line : picture.lines) {
    painter.setPen(line_pen(line.kind, style, scale));
    painter.drawLine(line.line);
  }
  const bool finished =
      std::ranges::all_of(picture.discs, [&](const app::PlotDiscs& of) {
        return discs(painter, of, style, scale, stop);
      });
  if (finished) {
    for (const app::PlotBar& of : picture.bars) {
      bar(painter, of, style, scale);
    }
    for (const app::PictureText& text : picture.texts) {
      paint_text(painter, text, style.picture, scale);
    }
  }
  painter.restore();
  return finished;
}

}  // namespace mov::ui
