// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QByteArray>
#include <QLocale>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <utility>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/write_error.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/export.hpp"
#include "mov/view/viewport.hpp"

/// A chart or a plot as an image: what is on the page, and what Export needs of
/// ui, which has the fonts, the colors and the painters
/// (mov/ui/chart/chart_image.hpp, plot_image.hpp). app sees neither QImage nor
/// QPdfWriter, only the bytes. A picture (chart_picture.hpp, plot_picture.hpp)
/// is what is laid out; an image is the file made of it.
namespace mov::app {

class Chart;

/// An image file's bytes, or export_cancelled() once the token asked its
/// painter to stop.
using ImageBytes = std::expected<QByteArray, ExportError>;

/// Where an image may be painted.
enum class PaintThread : std::uint8_t {
  pool,
  /// QPdfWriter is not among the devices that Qt lets another thread paint on.
  gui,
};

/// The page of an image and who paints a laid out `Picture` on it, as plain
/// values taken at the press of Export: what the user does to the window later
/// does not reach them.
template <class Picture>
struct PageFor {
  QSizeF size;
  /// Rows past those that `size` has room for may make the picture so high.
  double max_height;
  /// Device units per inch: logical_dpi is one per logical pixel.
  double dpi;
  view::LineWidths line_widths;
  /// See PictureInputs::text_size.
  std::function<QSizeF(const QString&, PictureFont)> text_size;
  std::function<ImageBytes(const Picture&, const core::StopToken&)> paint;
  PaintThread paint_on;
};
/// A chart's.
using ImagePage = PageFor<ChartPicture>;

/// mov::ui::image_page: the page for an image in a format with so many panes,
/// in the window's theme as it is now (a PDF's always light). Called on the GUI
/// thread.
using ImagePageSource =
    std::function<ImagePage(view::ImageFormat format, std::size_t panes)>;

/// An image to make, whatever it is of. It holds values alone.
struct ImageJob {
  using Paint = std::function<ImageBytes(const core::StopToken&)>;
  /// Lays the picture out and gives what paints it. For a pool thread.
  std::function<std::expected<Paint, ImageExportError>()> lay_out;
  /// Where Paint may be called.
  PaintThread paint_on;
};
/// The job of a picture that `lay_out` makes, painted as `page` has it. It
/// gives an optional Picture: none is no_room.
template <class Picture, std::invocable LayOut>
[[nodiscard]] ImageJob image_job(LayOut lay_out, const PageFor<Picture>& page) {
  return {.lay_out = [lay_out = std::move(lay_out), paint = page.paint]()
              -> std::expected<ImageJob::Paint, ImageExportError> {
            std::optional<Picture> picture = lay_out();
            if (not picture) {
              return std::unexpected{ImageExportError::no_room};
            }
            return [picture = *std::move(picture),
                    paint](const core::StopToken& stop) {
              return paint(picture, stop);
            };
          },
          .paint_on = page.paint_on};
}

/// "MetOceanViewer 5.0.0": what made a file.
[[nodiscard]] QString made_by();
/// "MetOceanViewer 5.0.0 · made Dec 25, 2026, 09:12 UTC": an image's last line.
[[nodiscard]] QString made_line(const QLocale& locale, core::Time made);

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

/// How many panes a picture of `chart` as it is now has.
[[nodiscard]] std::size_t picture_panes(const Chart& chart);

/// The picture to lay out of `chart` as it is now in `viewport`, made at
/// `made`, with `words` and the window over it and the application below it.
[[nodiscard]] PictureInputs picture_inputs(const Chart& chart,
                                           const view::Viewport& viewport,
                                           PictureWords words,
                                           const ImagePage& page,
                                           core::Time made);
/// The job of a chart's picture. One without panes has no room.
[[nodiscard]] ImageJob chart_job(PictureInputs inputs, const ImagePage& page);

}  // namespace mov::app
