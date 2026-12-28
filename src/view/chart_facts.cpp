// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/chart_facts.hpp"

#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <variant>
#include <vector>

#include "mov/core/series_ops.hpp"

namespace mov::view {

namespace {

/// What pane `pane`, holding the series `members`, shows: a fold over its
/// shown series. nullopt when all of them are hidden.
std::optional<ChartFact> pane_fact(std::size_t pane,
                                   std::span<const std::size_t> members,
                                   std::span<const SeriesDrawn> series) {
  bool any_shown = false;
  std::optional<core::ValueRange> values;
  for (const std::size_t i : members) {
    if (const Shown* shown = std::get_if<Shown>(&series[i])) {
      any_shown = true;
      values = core::join(values, shown->values);
    }
  }
  if (not any_shown) {
    return std::nullopt;
  }
  if (not values) {
    return PaneEmpty{.pane = pane};
  }
  return PaneRange{.pane = pane, .values = *values};
}

}  // namespace

std::vector<ChartFact> chart_facts(const FactInputs& chart) {
  std::vector<ChartFact> facts;
  if (chart.series.empty()) {
    return facts;
  }
  facts.reserve(chart.series.size() + 1 + chart.panes.size());
  const auto indices = std::views::iota(std::size_t{0}, chart.series.size());
  for (const std::size_t i : indices) {
    if (const Shown* shown = std::get_if<Shown>(&chart.series[i])) {
      facts.emplace_back(SeriesShown{.series = i, .values = shown->values});
    }
  }
  for (const std::size_t i : indices) {
    if (std::holds_alternative<Hidden>(chart.series[i])) {
      facts.emplace_back(SeriesHidden{.series = i});
    }
  }
  facts.emplace_back(WindowFact{.window = chart.window});
  for (const std::size_t p :
       std::views::iota(std::size_t{0}, chart.panes.size())) {
    if (const auto fact = pane_fact(p, chart.panes[p], chart.series)) {
      facts.push_back(*fact);
    }
  }
  return facts;
}

}  // namespace mov::view
