// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// view::chart_facts (docs/chart-design.md section 5.7): what the chart
// shows, as values in reading order.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <vector>

#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/view/chart_facts.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using view::ChartFact;

core::TimeRange window() {
  const core::Time start{
      std::chrono::sys_days{std::chrono::year{2026} / 9 / 1}};
  return core::TimeRange::make(start, start + std::chrono::hours{24}).value();
}

}  // namespace

TEST_CASE("chart_facts: shown series, hidden ones, the window, then the panes",
          "[view][chart_facts]") {
  const core::ValueRange levels{.min = -0.12, .max = 1.25};
  const std::vector<ChartFact> expected{
      view::SeriesShown{.series = 0},
      view::SeriesShown{.series = 2},
      view::SeriesHidden{.series = 1},
      view::SeriesHidden{.series = 3},
      view::WindowFact{.window = window()},
      view::PaneRange{.pane = 0, .values = levels},
      view::PaneEmpty{.pane = 1},
  };
  CHECK(view::chart_facts({.visible = {true, false, true, false},
                           .window = window(),
                           .panes = {levels, std::nullopt}}) == expected);
}

TEST_CASE("chart_facts of an empty chart is its window",
          "[view][chart_facts]") {
  CHECK(view::chart_facts({.visible = {}, .window = window(), .panes = {}}) ==
        std::vector<ChartFact>{view::WindowFact{.window = window()}});
}
