// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/view/axis_key.hpp"

/// Which of a chart's series are drawn, and in which panes: the same answer
/// for the lines, the readout and the keyboard (docs/chart-design.md §6.1).
namespace mov::app {

/// One drawing's choice among a content's series.
struct PaneChoice {
  const ChartContent& content;
  /// One flag per series of the content.
  const std::vector<bool>& visible;
  PaneLayout layout;
  /// At most this many panes are drawn, from the top; nullopt for all.
  std::optional<std::size_t> max_panes;
};

struct ChosenPane {
  /// All its series, hidden ones too: its first one is the pane's identity.
  view::AxisGroup group;
  /// The visible ones, as indices into the content: never empty.
  std::vector<std::size_t> shown;
};

struct ChosenPanes {
  /// Top to bottom.
  std::vector<ChosenPane> drawn;
  /// Those there was no room for.
  std::vector<ChosenPane> omitted;
};

/// The panes with a visible series, in the layout's order.
[[nodiscard]] ChosenPanes chosen_panes(const PaneChoice& choice);

}  // namespace mov::app
