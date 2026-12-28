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
using view::Hidden;
using view::Shown;

core::TimeRange window() {
  const core::Time start{
      std::chrono::sys_days{std::chrono::year{2026} / 9 / 1}};
  return core::TimeRange::make(start, start + std::chrono::hours{24}).value();
}

}  // namespace

TEST_CASE("chart_facts: shown series, hidden ones, the window, then the panes",
          "[view][chart_facts]") {
  const core::ValueRange observed{.min = -0.12, .max = 1.25};
  const core::ValueRange predicted{.min = 0.05, .max = 1.40};
  const std::vector<ChartFact> expected{
      view::SeriesShown{.series = 0, .values = observed},
      view::SeriesShown{.series = 2, .values = predicted},
      view::SeriesShown{.series = 3, .values = std::nullopt},
      view::SeriesHidden{.series = 1},
      view::WindowFact{.window = window()},
      // The join of its shown series.
      view::PaneRange{.pane = 0, .values = {.min = -0.12, .max = 1.40}},
      view::PaneEmpty{.pane = 1},
  };
  CHECK(view::chart_facts({.series = {Shown{.values = observed}, Hidden{},
                                      Shown{.values = predicted},
                                      Shown{.values = std::nullopt}},
                           .window = window(),
                           .panes = {{0, 1, 2}, {3}}}) == expected);
}

TEST_CASE("chart_facts: a pane counts its shown series only",
          "[view][chart_facts]") {
  const core::ValueRange values{.min = 1.0, .max = 2.0};
  // Pane 0 is all hidden, which is not "no value in the window": it gives no
  // fact. Pane 1 has a value in one of its two shown series.
  const std::vector<ChartFact> expected{
      view::SeriesShown{.series = 1, .values = std::nullopt},
      view::SeriesShown{.series = 2, .values = values},
      view::SeriesHidden{.series = 0},
      view::WindowFact{.window = window()},
      view::PaneRange{.pane = 1, .values = values},
  };
  CHECK(view::chart_facts({.series = {Hidden{}, Shown{.values = std::nullopt},
                                      Shown{.values = values}},
                           .window = window(),
                           .panes = {{0}, {1, 2}}}) == expected);
}

TEST_CASE("chart_facts of a chart without series are none",
          "[view][chart_facts]") {
  CHECK(view::chart_facts({.series = {}, .window = window(), .panes = {}})
            .empty());
}
