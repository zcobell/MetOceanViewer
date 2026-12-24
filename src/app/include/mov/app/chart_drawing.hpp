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
#include "mov/app/chart_values.hpp"
#include "mov/core/time.hpp"
#include "mov/view/time_ticks.hpp"
#include "mov/view/value_axis.hpp"
#include "mov/view/viewport.hpp"

/// The chart drawn at one size over one window, as values: the lines, the
/// panes with their value ticks, and the time ticks (docs/chart-design.md
/// §6.1, level 1). Pure functions over a ChartContent. A ChartSurface runs
/// them on the GUI thread for the screen, chart_picture on the pool for an
/// image, so both draw the same chart.
namespace mov::app {

/// A series' lines and lone points, in milliseconds since the epoch and in
/// the series' unit; none for a series that is not drawn.
struct SeriesLines {
  /// One list per unbroken line (view::decimate), each of two points or more.
  QList<QList<QPointF>> lines;
  /// Samples with a gap on both sides, which no line can show.
  QList<QPointF> markers;
};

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
  /// "Water level", "Residual"; a quantity without a name of its own gives
  /// its first series' label.
  QString title;
  /// "m above MLLW", "m", or empty.
  QString unit;
  /// "No observations yet" when the pane has no value in a window that
  /// reaches past now; else empty.
  QString empty_text;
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
  NowAndWindow now;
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
};

struct DrawingInputs {
  /// It has a span (else it has no viewport).
  const ChartContent& content;
  /// One flag per series of the content.
  const std::vector<bool>& visible;
  PaneLayout layout;
  view::Viewport viewport;
  /// Sanitized (see sanitized).
  const SurfaceGeometry& geometry;
  core::Time now;
  /// At most this many panes are drawn, from the top; nullopt for all.
  std::optional<std::size_t> max_panes;
  /// The drawing before, of the same content and layout: a pane without a value
  /// in the window keeps its range. nullptr for none.
  const Drawing* previous;
  QLocale locale;
};

/// `geometry` with every length that is not finite or not positive as 0, and
/// such a pixel ratio as 1.
[[nodiscard]] SurfaceGeometry sanitized(SurfaceGeometry geometry);

/// Level 1. O(columns (16 + log n)) per shown series (view::decimate).
[[nodiscard]] Drawing make_drawing(const DrawingInputs& in);

/// The overview: the whole span of the first pane's shown series, the pane of
/// the overlay layout, so that every station of a compare chart is in it
/// however the panes above are laid out.
struct Overview {
  /// One per series of the content; empty for one that is not in it.
  std::vector<SeriesLines> series;
  OverviewAxis axis;
};

/// The overview `width_px` wide; no lines at 0. It depends on the content,
/// the visibility and the width, not on the window.
[[nodiscard]] Overview make_overview(const ChartContent& content,
                                     const std::vector<bool>& visible,
                                     double width_px,
                                     double device_pixel_ratio);

}  // namespace mov::app
