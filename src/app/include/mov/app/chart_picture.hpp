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
#include <optional>
#include <vector>

#include "mov/app/chart_color.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/core/time.hpp"
#include "mov/view/dash.hpp"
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

/// A text, centered on or beginning or ending at its place.
struct PictureText {
  enum class Align : std::uint8_t { left, center, right };
  /// The point its box touches: the middle of the box's left edge, its
  /// center, or the middle of its right edge.
  QPointF at;
  Align align;
  PictureFont font;
  PictureInk ink;
  QString text;
  friend bool operator==(const PictureText&, const PictureText&) = default;
};

/// A straight line: the grid, the axis, the line at now.
struct PictureRule {
  QLineF line;
  PictureInk ink;
  friend bool operator==(const PictureRule&, const PictureRule&) = default;
};

/// A series' curves in a pane.
struct PictureCurves {
  ChartColor color;
  /// The observed series, drawn wider than the others.
  bool observed;
  /// As SeriesLines::pattern.
  view::LinePattern pattern;
  QList<QList<QPointF>> lines;
  QList<QPointF> markers;
};

/// A series' mark in the legend, beside its name.
struct PictureSwatch {
  enum class Shape : std::uint8_t {
    line,  ///< across the middle of the box, in `pattern`
    /// The whole box: for the series of a pane that has a line too dense to
    /// follow (SeriesLines::dense). There lines are bands of color, and in
    /// print without color of gray, whose tone a block shows better than a
    /// line.
    block,
  };
  QRectF box;
  ChartColor color;
  /// As PictureCurves::observed.
  bool observed;
  Shape shape;
  /// As the series' line is drawn in this picture: solid where that is too
  /// dense for its own.
  view::LinePattern pattern;
};

/// A compared station's letter on a disc view::letter_disc_px wide, right of
/// the plot, where its line ends: which line is whose in print without color.
struct PictureLetter {
  /// The disc's.
  QPointF center;
  /// From the line's end to the disc, unless the line ends too far from it.
  std::optional<QLineF> leader;
  ChartColor color;
};

struct PicturePane {
  /// Curves are clipped to it: a line runs on to the sample past its edge.
  QRectF plot;
  std::vector<PictureCurves> series;
};

struct ChartPicture {
  /// PictureInputs::title, whole: a document's title.
  QString title;
  QSizeF size;
  /// Device units per logical pixel: line widths and marker sizes scale by
  /// it.
  double scale;
  /// Painted in this order: rules, panes, letters, legend, texts.
  std::vector<PictureRule> rules;
  std::vector<PicturePane> panes;
  /// None in a pane too low for all of its.
  std::vector<PictureLetter> letters;
  /// One for each shown series; its name is among the texts.
  std::vector<PictureSwatch> legend;
  std::vector<PictureText> texts;
};

/// Logical pixels to the inch.
inline constexpr double logical_dpi = 96.0;
/// What a picture leaves free at its edges, in logical pixels: a sixth of an
/// inch, and a part of the half inch around a PDF's chart (ui::pdf_page).
inline constexpr double picture_margin_px = 16.0;

/// All of a chart that its picture depends on, as values: safe to hand to
/// the pool. It shares the series.
struct PictureInputs {
  ChartContent content;
  /// One flag per series of the content.
  std::vector<bool> visible;
  /// Chart::image_layout.
  PaneLayout layout;
  /// The window drawn.
  view::Viewport viewport;
  /// When it was asked for: where the line at now stands.
  core::Time now;
  /// The picture's size in device units. Rows of the legend past the first
  /// make it higher, up to max_height, so that the panes keep their room.
  QSizeF size;
  double max_height;
  /// Device units per inch: logical_dpi is one per logical pixel.
  double dpi;
  /// How wide the painter draws the lines, in logical pixels: whether a line
  /// has its pattern depends on it (view::drawn_pattern).
  view::LineWidths line_widths;
  /// The title, and the lines of the title block under it; then the line at
  /// the picture's foot. One wider than the picture ends in "…".
  QString title;
  QStringList title_lines;
  QString footer;
  /// What the legend adds after each series' name, by series: where a compared
  /// station is from. A series past its end has none.
  QStringList legend_notes = {};
  /// A text's width and height in device units. It is called on the thread
  /// that runs chart_picture, a pool thread, so it must own plain values (a
  /// family, a weight and a size per PictureFont) and make its QFont and
  /// QFontMetricsF there. Capturing either is a data race: copies share their
  /// data with the GUI thread's fonts, and measuring writes to it.
  std::function<QSizeF(const QString&, PictureFont)> text_size;
  QLocale locale;
};

/// Lays the chart out: the title block, the legend, the panes, the time axis
/// and the footer. As in the expanded chart, stacked panes are equally tall,
/// and of several overlaid ones the first is twice as tall as each other one.
/// The lines are decimated at the picture's own width. A size with no room for
/// the panes gives a picture without curves. Total.
[[nodiscard]] ChartPicture chart_picture(const PictureInputs& in);

}  // namespace mov::app
