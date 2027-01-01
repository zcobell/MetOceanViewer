// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <QStringList>
#include <cstddef>
#include <functional>

#include "mov/app/chart_picture.hpp"
#include "mov/app/image_job.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/time.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/export.hpp"
#include "mov/view/viewport.hpp"

/// A chart as an image: its page, what is on it, and the job of making it.
namespace mov::app {

class Chart;

/// A chart's page.
struct ChartPage : PageFor<ChartPicture> {
  /// Rows past those that `size` has room for may make the picture so high.
  double max_height;
  view::LineWidths line_widths;
};

/// mov::ui::chart_page: the page for an image in a format with so many panes,
/// in the window's theme as it is now (a PDF's always light). Called on the GUI
/// thread.
using ChartPageSource =
    std::function<ChartPage(view::ImageFormat format, std::size_t panes)>;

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
                                           const ChartPage& page,
                                           core::Time made);
/// The job of a chart's picture. One without panes has no room.
[[nodiscard]] ImageJob chart_job(PictureInputs inputs, const ChartPage& page);

}  // namespace mov::app
