// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QPointF>
#include <cstddef>
#include <optional>
#include <vector>

#include "mov/app/chart_color.hpp"
#include "mov/app/chart_drawing.hpp"

/// The letters at the ends of a compare chart's lines (docs/chart-design.md
/// §7.3): a pure function over a Drawing.
namespace mov::app {

/// A station's letter, on its disc in the column right of a pane's plot.
struct LineLetter {
  /// Which series of the content it is of.
  std::size_t series;
  /// The pane's position in Drawing::panes.
  std::size_t pane;
  /// Its station's, which has the letter.
  ChartColor color;
  /// The disc's center, in pixels from the pane's top.
  double y;
  /// Where a leader to the disc begins, in pixels from the top left of the
  /// plot, always inside the pane: where the line ends, or at the pane's edge
  /// when that is up to a disc outside. nullopt for a line that ends farther
  /// outside, or more than view::letter_column_px before the plot's right edge.
  std::optional<QPointF> leader_from;
  friend bool operator==(const LineLetter&, const LineLetter&) = default;
};

/// The letters of `drawing`, in the order of the series: one for each series
/// with a letter that is seen in the window. Its line ends at its last value
/// there, or at the window's end when it runs on past it. Each disc stands as
/// near to the height of that end as the others allow (view::spread_labels).
/// The pane is scaled to the values in the window, so a line that runs on past
/// it can end outside, or cross the window without being inside at all: its
/// disc is at the pane's edge, and says where the line went. A pane too short
/// for all of its letters has none, nor has one without a height yet.
///
/// `scale` is the drawing's units per logical pixel, in which the discs have
/// their size: 1 for a surface, more for an image. The letters are in the
/// drawing's units.
[[nodiscard]] std::vector<LineLetter> line_letters(const Drawing& drawing,
                                                   double scale = 1.0);

}  // namespace mov::app
