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

/// A series the user has hidden. It has no range: nothing of it is drawn.
struct Hidden {
  friend constexpr bool operator==(Hidden, Hidden) = default;
};

/// A series that is drawn, with the smallest and largest value it takes in
/// the window; nullopt when it has no value there.
struct Shown {
  std::optional<core::ValueRange> values;
  friend constexpr bool operator==(const Shown&, const Shown&) = default;
};

using SeriesDrawn = std::variant<Hidden, Shown>;

/// The chart as it is drawn. Everything about a pane follows from its
/// series, so no field can contradict another.
struct FactInputs {
  /// Each of the chart's series, in the chart's order.
  std::vector<SeriesDrawn> series;
  /// The time window shown.
  core::TimeRange window;
  /// For each pane, top to bottom, its series as indices into `series`
  /// (AxisGroup::series). Precondition: every index is in range.
  std::vector<std::vector<std::size_t>> panes;
};

/// The series at index `series` is shown, with its values in the window as
/// in Shown.
struct SeriesShown {
  std::size_t series;
  std::optional<core::ValueRange> values;
  friend constexpr bool operator==(const SeriesShown&,
                                   const SeriesShown&) = default;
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

/// The smallest and largest value drawn in pane `pane`: the join of its
/// shown series' ranges. The data's range, not the axis' PlotRange: that is
/// padded, and it keeps the last range when nothing is visible.
struct PaneRange {
  std::size_t pane;
  core::ValueRange values;
  friend constexpr bool operator==(PaneRange, PaneRange) = default;
};

/// Pane `pane` has shown series, and none of them has a value in the window.
struct PaneEmpty {
  std::size_t pane;
  friend constexpr bool operator==(PaneEmpty, PaneEmpty) = default;
};

using ChartFact =
    std::variant<SeriesShown, SeriesHidden, WindowFact, PaneRange, PaneEmpty>;

/// The facts in the order they are read out: the shown series, the hidden
/// ones, the window, then the panes top to bottom. One fact per series and
/// one window; a pane whose series are all hidden gives none (its series are
/// read out as hidden). A chart without series gives no facts at all, not
/// even its window.
[[nodiscard]] std::vector<ChartFact> chart_facts(const FactInputs& chart);

}  // namespace mov::view
