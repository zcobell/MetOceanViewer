// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLineF>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include "mov/app/chart_picture.hpp"
#include "mov/app/hwm_legend.hpp"
#include "mov/app/hwm_plot_shown.hpp"
#include "mov/app/image_job.hpp"
#include "mov/core/time.hpp"
#include "mov/view/export.hpp"

/// The scatter plot of a layer of high-water marks laid out as an image or a
/// page, as chart_picture.hpp does a chart: every text, line and disc with its
/// place in device units. ui's PlotPainter paints it as it is.
namespace mov::app {

/// A straight line that means something, in the plot or before its meaning.
struct PlotLine {
  enum class Kind : std::uint8_t {
    band_limit,
    agreement,
    regression,
  };
  QLineF line;
  Kind kind;
  friend bool operator==(const PlotLine&, const PlotLine&) = default;
};

/// Discs of one class of marks. Those in the plot, and the one in the legend.
struct PlotDiscs {
  HwmClass hwm_class;
  QList<QPointF> centers;
};

/// How many marks a class has, as a bar.
struct PlotBar {
  QRectF box;
  HwmClass hwm_class;
};

struct PlotPicture {
  /// A document's title.
  QString title;
  QSizeF size;
  /// Device units per logical pixel: line widths and discs scale by it.
  double scale;
  /// The square that the heights span.
  QRectF plot;
  /// Painted in this order: bands, rules, lines, discs, bars, texts.
  /// The outlines of the band and of the piece of it before its meaning.
  std::vector<QList<QPointF>> bands;
  std::vector<PictureRule> rules;
  std::vector<PlotLine> lines;
  std::vector<PlotDiscs> discs;
  std::vector<PlotBar> bars;
  std::vector<PictureText> texts;
};

/// A plot's page.
struct PlotPage : PageFor<PlotPicture> {
  /// See PlotPictureInputs::most_discs.
  std::size_t most_discs;
};
/// mov::ui::plot_page: the page for an image in a format, in the window's
/// theme as it is now (a PDF's always light). Called on the GUI thread.
using PlotPageSource = std::function<PlotPage(view::ImageFormat format)>;

/// All of a plot that its picture depends on, as values: safe to hand to the
/// pool. It shares the marks.
struct PlotPictureInputs {
  HwmPlotted plot;
  /// The picture's size in device units, and how many of them an inch has.
  QSizeF size;
  double dpi;
  /// The line at the picture's foot.
  QString footer;
  /// See PictureInputs::text_size.
  std::function<QSizeF(const QString&, PictureFont)> text_size;
  /// The plot has no more discs, whatever the number of marks: what takes long
  /// to paint is the discs. At least 1.
  std::size_t most_discs;
};

/// Lays the plot out: the layer's name and how many marks it has, the plot with
/// the names of its axes, and beside it the statistics, the meaning of the
/// lines and the classes with how many marks each has; at the foot what made
/// it. nullopt for a page without room for a plot. Total.
///
/// Of marks of one class that lie within half a logical pixel there is one
/// disc; within more, as far as it takes, where there would be more than
/// `most_discs`. The marks are counted all the same.
[[nodiscard]] std::optional<PlotPicture> plot_picture(
    const PlotPictureInputs& in);

/// The job of the plot's picture, made at `made`.
[[nodiscard]] ImageJob plot_job(HwmPlotted plot, const PlotPage& page,
                                core::Time made);

}  // namespace mov::app
