// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLocale>
#include <QString>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/core/time.hpp"
#include "mov/view/viewport.hpp"

/// What the crosshair reads off a Drawing (docs/chart-design.md §5.7, §6.1,
/// level 2): pure functions, cheap enough for every move of the pointer.
namespace mov::app {

/// What a series has under the crosshair.
enum class ReadoutState : std::uint8_t {
  no_cursor,  ///< there is no crosshair, or the series is not drawn
  value,
  missing,    ///< a Missing sample: "Missing", never a neighbour's value
  dry,        ///< a Dry sample: "Dry"
  no_sample,  ///< no sample near enough, or not observed yet: "—"
};

/// The dot on a series' line at the sample under the crosshair.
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
  /// As in PaneSeries.
  int swatch;
  QString letter;
  bool predicted;
  /// Not hidden by the user: the legend's check box.
  bool visible;
  /// Visible and in a pane of this surface: the readout card lists these.
  bool drawn;
  ReadoutState state;
  /// "0.589 m", "Missing", "Dry", "—", or empty without a crosshair.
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
/// series' step, whichever is longer. A Missing or Dry sample after `now`
/// reads "—" unless the series is a prediction: nothing is missing yet.
[[nodiscard]] Readout make_readout(const ChartContent& content,
                                   const std::vector<bool>& visible,
                                   const Drawing* drawing,
                                   const view::Cursor& cursor, core::Time now,
                                   const QLocale& locale);

/// The series the keyboard steps along: the first shown one with a value in
/// the window, else the first shown one; nullopt when none is shown.
[[nodiscard]] std::optional<std::size_t> primary_series(
    const ChartContent& content, const std::vector<bool>& visible,
    core::TimeRange window);

}  // namespace mov::app
