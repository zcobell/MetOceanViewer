// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QByteArray>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <variant>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/write_error.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/view/export.hpp"
#include "mov/view/viewport.hpp"

/// A chart as an image (docs/chart-design.md §6.4, K13): what is on
/// the page, and what Export needs of ui, which has the fonts, the colors and
/// the painter (mov/ui/chart/chart_image.hpp). app sees neither QImage nor
/// QPdfWriter, only the bytes. A picture (chart_picture.hpp) is what is laid
/// out; an image is the file made of it.
namespace mov::app {

class Chart;

/// The file's bytes, or export_cancelled() once the token asks it to stop.
using ImagePainter = std::function<std::expected<QByteArray, ExportError>(
    const ChartPicture&, const core::StopToken&)>;

/// Where an ImagePainter may be called.
enum class PaintThread : std::uint8_t {
  pool,
  /// QPdfWriter is not among the devices that Qt lets another thread paint on.
  gui,
};

/// The page of an image and who paints it, as plain values taken at the press
/// of Export: what the user does to the window later does not reach them.
struct ImagePage {
  /// PictureInputs' fields of these names.
  QSizeF size;
  double max_height;
  double dpi;
  double min_dashed_swing_px;
  std::function<QSizeF(const QString&, PictureFont)> text_size;
  ImagePainter paint;
  PaintThread paint_on;
};

/// mov::ui::image_page: the page for an image in a format with so many panes,
/// in the window's theme as it is now (a PDF's always light). Called on the GUI
/// thread.
using ImagePageSource =
    std::function<ImagePage(view::ImageFormat format, std::size_t panes)>;

/// "MetOceanViewer 5.0.0": what made a file.
[[nodiscard]] QString made_by();

/// What an image says of its chart. Texts from outside are printable in it.
struct PictureWords {
  QString title;
  /// The line under it.
  QString line;
  /// What the legend adds to each series' name; empty where it adds nothing.
  QStringList legend_notes;
};

/// "NOAA CO-OPS · 8729840"; the source alone for a station named by its id.
[[nodiscard]] QString source_line(const StationFacts& station);
/// Of the Details chart, which is one station's.
[[nodiscard]] PictureWords station_words(const StationFacts& station);

/// How a picture of `chart` lays it out: stacked only while the expanded chart
/// is open and stacked, since the panel always overlays.
[[nodiscard]] PaneLayout picture_layout(const Chart& chart);

/// How many panes a picture of `chart` as it is now has.
[[nodiscard]] std::size_t picture_panes(const Chart& chart);

/// The picture to lay out of `chart` as it is now in `viewport`, made at
/// `made`, with `words` and the window over it and the application below it.
[[nodiscard]] PictureInputs picture_inputs(const Chart& chart,
                                           const view::Viewport& viewport,
                                           PictureWords words,
                                           const ImagePage& page,
                                           core::Time made);

}  // namespace mov::app
