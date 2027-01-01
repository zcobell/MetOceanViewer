// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QByteArray>
#include <QLocale>
#include <QSizeF>
#include <QString>
#include <concepts>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <utility>

#include "mov/app/chart_picture.hpp"
#include "mov/app/write_error.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"

/// An image to make, whatever it is of. A picture (chart_picture.hpp,
/// plot_picture.hpp) is what is laid out; an image is the file made of it. ui
/// has the fonts, the colors and the painters
/// (mov/ui/chart/chart_image.hpp): app sees neither QImage nor QPdfWriter, only
/// the bytes.
namespace mov::app {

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
  /// Device units per inch: logical_dpi is one per logical pixel.
  double dpi;
  /// See PictureInputs::text_size.
  std::function<QSizeF(const QString&, PictureFont)> text_size;
  std::function<ImageBytes(const Picture&, const core::StopToken&)> paint;
  PaintThread paint_on;
};

/// An image to make. It holds values alone.
struct ImageJob {
  /// Paints the image and gives its file's bytes. On PaintThread::gui its token
  /// never asks it to stop: a Cancel is an event of that thread, and waits.
  using Paint = std::function<ImageBytes(const core::StopToken&)>;
  /// Lays the picture out and gives what paints it. Called once, on a pool
  /// thread.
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

}  // namespace mov::app
