// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLineF>
#include <QList>
#include <QLocale>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <cstdint>
#include <functional>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/core/time.hpp"
#include "mov/view/viewport.hpp"

/// The chart laid out as an image or a page (docs/chart-design.md §6.1,
/// §6.4, K13): every text, line and curve with its place in device units.
/// ui's ChartPainter paints it as it is, on a QImage or a QPdfWriter, and
/// maps inks, slots and fonts to its palette and typefaces.
namespace mov::app {

enum class PictureInk : std::uint8_t {
  text_primary,
  text_secondary,
  grid,
  axis,
  now,
};

enum class PictureFont : std::uint8_t {
  title,   ///< the picture's title
  strong,  ///< pane titles and dates on the time axis
  label,   ///< everything else
};

/// A text, centred on or beginning or ending at its place.
struct PictureText {
  enum class Align : std::uint8_t { left, center, right };
  /// The point its box touches: the middle of the box's left edge, its
  /// centre, or the middle of its right edge.
  QPointF at;
  Align align;
  PictureFont font;
  PictureInk ink;
  QString text;
  friend bool operator==(const PictureText&, const PictureText&) = default;
};

/// A straight line: the grid, the axis, its ticks, the line at now.
struct PictureRule {
  QLineF line;
  PictureInk ink;
  friend bool operator==(const PictureRule&, const PictureRule&) = default;
};

/// A series' curves in a pane, or its swatch in the legend.
struct PictureCurves {
  ChartColor color;
  /// The observed series, drawn wider than the others.
  bool observed;
  /// The predicted series, drawn dashed.
  bool predicted;
  QList<QList<QPointF>> lines;
  QList<QPointF> markers;
};

struct PicturePane {
  /// Curves are clipped to it: a line runs on to the sample past its edge.
  QRectF plot;
  std::vector<PictureCurves> series;
};

struct ChartPicture {
  QSizeF size;
  /// Device units per logical pixel: line widths and marker sizes scale by
  /// it.
  double scale;
  /// Painted in this order: rules, panes, legend, texts.
  std::vector<PictureRule> rules;
  std::vector<PicturePane> panes;
  /// Each legend entry's swatch, one line; its label is among the texts.
  std::vector<PictureCurves> legend;
  std::vector<PictureText> texts;
};

/// All of a chart that its picture depends on, as values: safe to hand to
/// the pool. It shares the series.
struct PictureInputs {
  ChartContent content;
  /// One flag per series of the content.
  std::vector<bool> visible;
  /// The window drawn.
  view::Viewport viewport;
  /// When it was asked for: where the line at now stands.
  core::Time now;
  /// The picture's size in device units, and their number per inch (96 is
  /// one per logical pixel).
  QSizeF size;
  double dpi;
  /// The title, and the lines of the title block under it.
  QString title;
  QStringList title_lines;
  /// A text's width and height in device units. Called on the thread that
  /// runs chart_picture.
  std::function<QSizeF(const QString&, PictureFont)> text_size;
  QLocale locale;
};

/// Lays the chart out: the title block, the legend, the panes (the first of
/// several twice as tall as each other one, as in the expanded chart) and the
/// time axis. The lines are decimated at the picture's own width. A size with
/// no room for the panes gives a picture without curves. Total.
[[nodiscard]] ChartPicture chart_picture(const PictureInputs& in);

}  // namespace mov::app
