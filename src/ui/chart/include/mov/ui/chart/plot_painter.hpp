// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QColor>
#include <QList>

#include "mov/app/plot_picture.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/ui/chart/chart_painter.hpp"

class QPainter;

/// Paints the scatter plot of high-water marks that is laid out already
/// (app::PlotPicture) on an image or a page.
namespace mov::ui {

/// How a plot looks: as ScatterPlot.qml draws it. Lengths in logical pixels.
struct PlotStyle {
  /// Of the regression, and of the band's limits.
  QColor accent;
  /// Opaque, as it is on the surface.
  QColor band;
  /// By app::HwmClass::ramp, and the edge of every disc and bar.
  QList<QColor> classes;
  QColor edge;
  double edge_width;
  /// Of the largest class' discs, the edge included.
  double disc_radius;
  /// Dash and gap in line widths.
  QList<qreal> band_dashes;
  PictureStyle picture;
};

/// Paints `picture` with its corner at the painter's origin. The background is
/// the caller's. Every color is opaque and nothing is blended, so a PDF has no
/// transparency. False when `stop` ended it, the picture unfinished: it is
/// asked every some thousand discs.
[[nodiscard]] bool paint_plot(QPainter& painter,
                              const app::PlotPicture& picture,
                              const PlotStyle& style,
                              const core::StopToken& stop);

}  // namespace mov::ui
