// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QByteArray>
#include <QSizeF>
#include <QString>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <variant>

#include "mov/app/chart_picture.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/write_error.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_written.hpp"
#include "mov/view/export.hpp"
#include "mov/view/viewport.hpp"

/// The Details chart as an image (docs/chart-design.md §6.4, K13): what is on
/// the page, and what Export needs of ui, which has the fonts, the colors and
/// the painter. app sees neither QImage nor QPdfWriter, only the bytes.
namespace mov::app {

class Chart;

/// Why there are no bytes of an image.
enum class ImageExportError : std::uint8_t {
  /// The picture has no panes: its page is too small for them (chart_picture).
  no_room,
  /// The image could not be made or painted on: not enough memory.
  paint_begin_failed,
  /// It could not be turned into a file's bytes.
  encode_failed,
};

/// Why an export wrote no file: a writer's error, a cancel among them, or an
/// image's own.
using ExportError = std::variant<WriteError, ImageExportError>;
/// The error of an export that was told to stop.
[[nodiscard]] inline ExportError export_cancelled() {
  return WriteError{io::Error{io::Cancelled{}}};
}
/// What an export ends in. A Written converts to it.
using Exported = std::expected<io::FileWritten, ExportError>;

/// The page of an image and who paints it, as plain values taken at the press
/// of Export: what the user does to the window later does not reach them.
struct ImagePage {
  /// PictureInputs' fields of these names.
  QSizeF size;
  double dpi;
  double min_dashed_swing_px;
  std::function<QSizeF(const QString&, PictureFont)> text_size;
  /// The file's bytes, or export_cancelled() once the token asks it to stop. A
  /// PNG's is called on a pool thread, a PDF's on the GUI thread: QPdfWriter is
  /// none of the devices that Qt lets another one paint on.
  std::function<std::expected<QByteArray, ExportError>(const ChartPicture&,
                                                       const core::StopToken&)>
      paint;
};

/// ui's: the page for an image in a format with so many panes, in the window's
/// theme as it is now (a PDF's always light). Called on the GUI thread.
using ImagePageSource =
    std::function<ImagePage(view::ImageFormat format, std::size_t panes)>;

/// How many panes a picture of `chart` as it is now has.
[[nodiscard]] std::size_t picture_panes(const Chart& chart);

/// The picture to lay out of `chart` as it is now in `viewport`, made at
/// `made`, with the station and the window over it and the application below
/// it.
[[nodiscard]] PictureInputs picture_inputs(const Chart& chart,
                                           const view::Viewport& viewport,
                                           const StationFacts& station,
                                           const ImagePage& page,
                                           core::Time made);

}  // namespace mov::app
