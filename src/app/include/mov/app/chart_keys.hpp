// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <optional>
#include <variant>

#include "mov/app/chart_panes.hpp"
#include "mov/core/time.hpp"
#include "mov/view/time_ticks.hpp"
#include "mov/view/viewport.hpp"

/// Where the arrow keys take a surface's crosshair (docs/chart-design.md
/// §5.7), as pure functions over what the surface draws.
///
/// They follow the primary series: the first drawn one with a value in the
/// window, else the first drawn one. Past its ends they go on along the first
/// pane's other series (view::CursorPath), so a prediction can be read after
/// now.
namespace mov::app {

/// This many samples on, back when negative.
struct SampleSteps {
  int count;
};
/// This many steps of the time axis on, at least one sample.
struct TickSteps {
  int count;
  view::TimeStep step;
};
using KeyStep = std::variant<SampleSteps, TickSteps>;

/// nullopt when no series is drawn.
[[nodiscard]] std::optional<std::size_t> primary_series(const PaneChoice& panes,
                                                        core::TimeRange window);

/// The crosshair's time after `step`. It goes on from `cursor`, the pointer's
/// too; without one the first step puts it at the sample nearest the window's
/// middle. nullopt when there is no sample to go to.
[[nodiscard]] std::optional<core::Time> stepped(const PaneChoice& panes,
                                                const view::Viewport& viewport,
                                                const view::Cursor& cursor,
                                                const KeyStep& step);

/// Where a crosshair the keyboard put at `at` belongs once other series are
/// drawn: the sample nearest `at` of those the keys now follow; nullopt when
/// there is none.
[[nodiscard]] std::optional<core::Time> anchored(const PaneChoice& panes,
                                                 const view::Viewport& viewport,
                                                 core::Time at);

}  // namespace mov::app
