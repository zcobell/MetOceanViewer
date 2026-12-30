// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QLocale>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <cstddef>
#include <optional>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_panes.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/core/time.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/time_ticks.hpp"
#include "mov/view/value_axis.hpp"
#include "mov/view/viewport.hpp"

/// The chart drawn at one size over one window, as values: the lines, the
/// panes with their value ticks, and the time ticks (docs/chart-design.md
/// §6.1, level 1). Pure functions over a ChartContent. A ChartSurface runs
/// them on the GUI thread for the screen, chart_picture on the pool for an
/// image, so both draw the same chart, but for a pane without a value in the
/// window: the screen keeps its last range, the image has none to keep.
namespace mov::app {

/// A series' lines and lone points, in milliseconds since the epoch and in
/// the series' unit; none for a series that is not drawn.
struct SeriesLines {
  /// One list per unbroken line (view::decimate), each of two points or more.
  QList<QList<QPointF>> lines;
  /// A sample of each stretch between two gaps that is too short to be seen as
  /// a line: most have just the one.
  QList<QPointF> markers;
  /// Which series it is, and its color and style.
  PaneSeries series;
  /// Its swings are too close together to be told apart
  /// (view::dashes_show, for a line as wide as a prediction's whichever it is,
  /// so that the lines of one pane agree): the line is a band of color. A
  /// picture's swatch is a block then (PictureSwatch::Shape::block).
  bool dense;
  /// What the line is stroked with (view::drawn_pattern): the series' own
  /// pattern, or solid where that cannot be seen. On the screen its swatches
  /// have its own at every zoom.
  view::LinePattern pattern;
};

/// Series `index` of a content, as its pane draws it.
[[nodiscard]] PaneSeries pane_series(const ChartSeries& series,
                                     std::size_t index);

/// A value tick: its label and gridline.
struct ValueTickMark {
  /// Pixels from the pane's top.
  double y;
  QString text;
  /// The zero of a pane of differences, whose line is drawn stronger.
  bool zero_line;
  friend bool operator==(const ValueTickMark&, const ValueTickMark&) = default;
};

/// A time tick.
struct TimeTickMark {
  core::Time at;
  /// Pixels from the window's start.
  double x;
  /// "14:00", "01:00 CDT" for a time that occurs twice, "Nov 3", "Nov 2024",
  /// "2024".
  QString text;
  /// Names a day or more, not a time of day: drawn semibold.
  bool names_date;
  friend bool operator==(const TimeTickMark&, const TimeTickMark&) = default;
};

struct PaneDrawing {
  /// The pane's identity among the panes of its content: its first series'
  /// index, hidden or not. It stays when another pane goes.
  std::size_t key;
  /// The content's first pane, whatever is hidden: a heading over the chart
  /// that names the content's first series is this pane's title too.
  [[nodiscard]] bool leads_content() const noexcept { return key == 0; }
  /// The series drawn in it, as indices into the content: the shown ones.
  std::vector<std::size_t> series;
  double height_px;
  /// What its shown series span in the window, padded (view::autoscale); the
  /// last such range while they have no value there.
  view::PlotRange fitted;
  /// The value axis: `fitted`, with headroom in the first pane.
  view::PlotRange range;
  std::vector<ValueTickMark> ticks;
  /// How a value read off this pane is written (view::value_notation).
  view::LabelNotation notation;
  /// "Water level", "Residual" (chart_words::pane_title); a compared station's
  /// own pane is titled by it (station_pane_title).
  QString title;
  /// "m above MLLW", "m", or empty.
  QString unit;
  /// What a pane with nothing drawn in the window says; else empty. "No
  /// observations yet" when the window reaches past now and nothing could have
  /// been observed by now, not even a Missing sample; else "No values in this
  /// range", or while zoomed "No values here".
  QString empty_text;

  /// Where `value` stands, in pixels from the pane's top: the one formula for
  /// the ticks, the lines of an image and the crosshair's dots.
  [[nodiscard]] double y_of(double value) const {
    return (1.0 - range.fraction_of(value)) * height_px;
  }
};

/// Where now lies as seen from a window: all of now that a Drawing depends
/// on, so a minute's passing redraws the lines only when this changes.
struct NowAndWindow {
  /// The window contains now.
  bool inside;
  /// The window reaches past now.
  bool ends_later;
  friend bool operator==(const NowAndWindow&, const NowAndWindow&) = default;
};

[[nodiscard]] NowAndWindow now_and_window(core::TimeRange window,
                                          core::Time now) noexcept;

struct Drawing {
  /// The window everything here is drawn in.
  view::Viewport viewport;
  NowAndWindow now_in_window;
  double width_px;
  /// Half a column of the lines' decimation: how near a sample must be to
  /// the cursor to be under it, at least.
  core::Time::duration half_column;
  std::vector<PaneDrawing> panes;
  /// The titles of the panes there was no room for (DrawingInputs::max_panes).
  QStringList omitted_panes;
  /// One per series of the content.
  std::vector<SeriesLines> series;
  std::vector<TimeTickMark> ticks;
  /// The ticks' step; nullopt without ticks.
  std::optional<view::TimeStep> step;
  /// The zone's abbreviation in the window: "CST", or "CST/CDT" when the
  /// clocks change inside it.
  QString zone;

  /// Where `t` stands, in pixels from the window's start: the one formula for
  /// the crosshair, the dots, the line at now and the lines of an image.
  [[nodiscard]] double x_of(core::Time t) const {
    return viewport.fraction_of(t) * width_px;
  }
  /// Where a point of SeriesLines stands in `pane`, one of these panes, in
  /// pixels from the top left of its plot. A point just outside the window may
  /// lie many plots away.
  [[nodiscard]] QPointF place(const PaneDrawing& pane, QPointF point) const;
};

/// The size a chart is drawn at, in pixels. Every length is finite and not
/// negative; without a width there are no lines and no time ticks, without a
/// height a pane has no value ticks.
struct DrawingSize {
  /// The plot area's width, the same for every pane.
  double width_px;
  /// Device pixels per pixel, positive: the lines have a column for each.
  double device_pixel_ratio;
  /// Top to bottom. A pane past its end has no height.
  QList<double> pane_heights_px;
  /// The least distance between two time labels of each kind, and between two
  /// value ticks.
  view::TimeLabelSpacing time_labels;
  double min_value_spacing_px;
  /// Kept free of lines at the top of the first pane, for what stands there
  /// (K23).
  double free_top_px;
  /// In the plot's unit: when a line has its pattern (view::drawn_pattern).
  view::LineWidths line_widths;
};

struct DrawingInputs {
  /// Its content has a span (else there is no viewport).
  PaneChoice panes;
  view::Viewport viewport;
  const DrawingSize& size;
  core::Time now;
  /// The drawing before, of the same content and layout: a pane without a value
  /// in the window keeps its range. nullptr for none.
  const Drawing* previous;
  QLocale locale;
};

/// Level 1. O(columns (16 + log n)) per shown series (view::decimate).
[[nodiscard]] Drawing make_drawing(const DrawingInputs& in);

/// The overview: the whole span of the first pane's shown series, the pane of
/// the overlay layout, so that every station of a compare chart is in it
/// however the panes above are laid out.
struct Overview {
  /// One per series of the content; empty for one that is not in it.
  std::vector<SeriesLines> series;
  OverviewAxis axis;
  /// The time axis' ticks over the whole span that name a day or more.
  QList<OverviewDate> dates;
};

/// As in DrawingSize. Without a width there is no overview.
struct OverviewSize {
  double width_px;
  double device_pixel_ratio;
  view::TimeLabelSpacing time_labels;
  view::LineWidths line_widths;
};

/// It depends on the content, the visibility and the size, not on the window.
[[nodiscard]] Overview make_overview(const ChartContent& content,
                                     const std::vector<bool>& visible,
                                     const OverviewSize& size,
                                     const QLocale& locale);

}  // namespace mov::app
