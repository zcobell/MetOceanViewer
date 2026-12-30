// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLocale>
#include <QString>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "mov/app/chart_color.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/viewport.hpp"

/// What the crosshair reads off a Drawing (docs/chart-design.md §5.7, §6.1,
/// level 2): pure functions, cheap enough for every move of the pointer.
namespace mov::app {

/// What a series has under the crosshair.
enum class ReadoutState : std::uint8_t {
  none,       ///< there is no crosshair, or the series is not drawn
  value,      ///< a value, under the crosshair or on the line it crosses
  missing,    ///< a Missing sample where the line is broken: "Missing"
  dry,        ///< a Dry sample: "Dry"
  no_sample,  ///< no sample near enough, or not observed yet: "—"
};

/// What a sample at `at` is to its reader. A Missing or Dry one after `now` is
/// no_sample unless the series is a prediction: nothing is missing yet.
[[nodiscard]] ReadoutState sample_state(const core::Sample& sample,
                                        core::Time at, view::SeriesRole role,
                                        core::Time now);

/// The dot on a series' line at the sample that is read.
struct ReadoutDot {
  /// The pane's position in Drawing::panes.
  std::size_t pane;
  double x;
  double y;
  friend bool operator==(const ReadoutDot&, const ReadoutDot&) = default;
};

/// One series' row in the readout card or the legend.
struct ReadoutRow {
  QString label;
  ChartColor color;
  /// As in PaneSeries.
  view::LinePattern pattern;
  /// Not hidden by the user: the legend's check box.
  bool visible;
  /// Visible and in a pane of this surface: the readout card lists these.
  bool drawn;
  ReadoutState state;
  /// "0.589 m", "1.25 m at 12:40", "Missing", "Dry", "—", or empty without a
  /// crosshair. Of a compared station with its datum: "0.589 m MLLW".
  QString text;
  /// Set exactly for a value inside the window.
  std::optional<ReadoutDot> dot;
  friend bool operator==(const ReadoutRow&, const ReadoutRow&) = default;
};

struct Readout {
  ChartCursor cursor;
  NowMark now;
  /// One per series of the content, in its order.
  std::vector<ReadoutRow> rows;
};

/// Level 2, for the drawing of this content (nullptr when it has none: its
/// series have rows, and there is no crosshair). O(log n) per drawn series.
///
/// The sample under the crosshair is the nearest of the series' own times,
/// Missing and Dry samples counted (K21), within half a column or half the
/// series' step, whichever is longer. Where that is Missing, or there is none,
/// but the line runs through the crosshair (PlotSeries::nearest_on_line), the
/// line's nearest value is read, with its time. So "Missing" is said only
/// where the line is broken, and no value is read across a break. A sample
/// after `now` reads as sample_state has it.
[[nodiscard]] Readout make_readout(const ChartContent& content,
                                   const std::vector<bool>& visible,
                                   const Drawing* drawing,
                                   const view::Cursor& cursor, core::Time now,
                                   const QLocale& locale);

}  // namespace mov::app
