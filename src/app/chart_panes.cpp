// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_panes.hpp"

#include <cstddef>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/axis_key.hpp"

namespace mov::app {

ChosenPanes chosen_panes(const PaneChoice& choice) {
  ChosenPanes out;
  for (view::AxisGroup& group : view::shown_groups(
           choice.content.panes(choice.layout), choice.visible)) {
    std::vector<std::size_t> shown = core::to_vector(
        group.series | std::views::filter([&choice](std::size_t i) -> bool {
          return choice.visible[i];
        }));
    const bool room =
        not choice.max_panes or out.drawn.size() < *choice.max_panes;
    (room ? out.drawn : out.omitted)
        .push_back({.group = std::move(group), .shown = std::move(shown)});
  }
  return out;
}

}  // namespace mov::app
