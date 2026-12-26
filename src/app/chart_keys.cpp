// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_keys.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <optional>
#include <ranges>
#include <variant>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_panes.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/cursor_path.hpp"
#include "mov/view/decimate.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/time_ticks.hpp"
#include "mov/view/viewport.hpp"

namespace mov::app {
namespace {

using core::Time;

/// The first of the drawn panes' series, in the content's order, with a value
/// in the window; else the first of them.
[[nodiscard]] std::optional<std::size_t> primary_among(
    const ChosenPanes& panes, const ChartContent& content,
    core::TimeRange window) {
  std::vector<std::size_t> drawn =
      core::to_vector(panes.drawn | std::views::transform(&ChosenPane::shown) |
                      std::views::join);
  if (drawn.empty()) {
    return std::nullopt;
  }
  std::ranges::sort(drawn);
  const auto with_value = std::ranges::find_if(drawn, [&](std::size_t i) {
    return view::visible_range(content.series()[i].series->plot(), window)
        .has_value();
  });
  return with_value == drawn.end() ? drawn.front() : *with_value;
}

[[nodiscard]] view::CursorPath path_through(const PaneChoice& choice,
                                            const view::Viewport& viewport) {
  const ChosenPanes panes = chosen_panes(choice);
  std::vector<const view::ShownSeries*> series;
  const auto add = [&](std::size_t i) {
    series.push_back(choice.content.series()[i].series.get());
  };
  if (const auto primary =
          primary_among(panes, choice.content, viewport.window())) {
    add(*primary);
    std::ranges::for_each(panes.drawn.front().shown, add);
  }
  return view::CursorPath::along(series, viewport.span());
}

[[nodiscard]] std::optional<Time> time_of(const view::Cursor& cursor,
                                          const view::Viewport& viewport) {
  return std::visit(
      core::Overloaded{[](view::NoCursor) { return std::optional<Time>{}; },
                       [&](view::PointerAt p) {
                         return std::optional{viewport.time_at(p.fraction)};
                       },
                       [](view::KeyedAt k) { return std::optional{k.at}; }},
      cursor);
}

[[nodiscard]] Time::duration length_of(const view::TimeStep& step) {
  return std::visit(
      core::Overloaded{
          [](view::ClockStep s) { return Time::duration{s.length}; },
          [](view::DayStep s) {
            return Time::duration{std::chrono::days{s.count}};
          },
          [](view::MonthStep s) {
            return Time::duration{std::chrono::months{s.count}};
          }},
      step);
}

}  // namespace

std::optional<std::size_t> primary_series(const PaneChoice& panes,
                                          core::TimeRange window) {
  return primary_among(chosen_panes(panes), panes.content, window);
}

std::optional<Time> stepped(const PaneChoice& panes,
                            const view::Viewport& viewport,
                            const view::Cursor& cursor, const KeyStep& step) {
  const view::CursorPath path = path_through(panes, viewport);
  const std::optional<Time> from = time_of(cursor, viewport);
  if (not from) {
    return path.nearest(viewport.time_at(0.5));
  }
  return std::visit(
      core::Overloaded{[&](SampleSteps s) { return path.step(*from, s.count); },
                       [&](const TickSteps& s) {
                         // A step is at most 10,000 years, so 1,000 of them fit
                         // a duration.
                         return path.step(*from,
                                          length_of(s.step) *
                                              std::clamp(s.count, -1000, 1000));
                       }},
      step);
}

std::optional<Time> anchored(const PaneChoice& panes,
                             const view::Viewport& viewport, Time at) {
  return path_through(panes, viewport).nearest(at);
}

}  // namespace mov::app
