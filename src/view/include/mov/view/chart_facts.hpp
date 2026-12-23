// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <optional>
#include <variant>
#include <vector>

#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"

/// What a chart shows, as values, for its accessible description
/// (docs/chart-design.md sections 5.7 and 7.5). app words them: the labels,
/// the display zone, the units and the locale are its.
namespace mov::view {

/// The chart as it is drawn.
struct FactInputs {
  /// Whether each of the chart's series is shown, in the chart's order.
  std::vector<bool> visible;
  /// The time window shown.
  core::TimeRange window;
  /// For each pane, top to bottom, the values its shown series take in the
  /// window (what view::autoscale is given); nullopt when they have none.
  std::vector<std::optional<core::ValueRange>> panes;
};

/// The series at index `series` is shown.
struct SeriesShown {
  std::size_t series;
  friend constexpr bool operator==(SeriesShown, SeriesShown) = default;
};

/// The series at index `series` is hidden by the user.
struct SeriesHidden {
  std::size_t series;
  friend constexpr bool operator==(SeriesHidden, SeriesHidden) = default;
};

/// The time window shown.
struct WindowFact {
  core::TimeRange window;
  friend constexpr bool operator==(const WindowFact&,
                                   const WindowFact&) = default;
};

/// The smallest and largest value drawn in pane `pane`. The data's range,
/// not the axis' PlotRange: that is padded, and it keeps the last range
/// when nothing is visible.
struct PaneRange {
  std::size_t pane;
  core::ValueRange values;
  friend constexpr bool operator==(PaneRange, PaneRange) = default;
};

/// Pane `pane` has no value in the window.
struct PaneEmpty {
  std::size_t pane;
  friend constexpr bool operator==(PaneEmpty, PaneEmpty) = default;
};

using ChartFact =
    std::variant<SeriesShown, SeriesHidden, WindowFact, PaneRange, PaneEmpty>;

/// The facts in the order they are read out: the shown series, the hidden
/// ones, the window, then each pane top to bottom. One fact per series and
/// per pane, and one window.
[[nodiscard]] std::vector<ChartFact> chart_facts(const FactInputs& chart);

}  // namespace mov::view
