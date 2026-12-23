// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/chart_facts.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <vector>

#include "mov/core/series_ops.hpp"

namespace mov::view {

namespace {

ChartFact pane_fact(std::size_t pane,
                    const std::optional<core::ValueRange>& values) {
  if (not values) {
    return PaneEmpty{.pane = pane};
  }
  return PaneRange{.pane = pane, .values = *values};
}

}  // namespace

std::vector<ChartFact> chart_facts(const FactInputs& chart) {
  const auto series = std::views::iota(std::size_t{0}, chart.visible.size());
  const auto panes = std::views::iota(std::size_t{0}, chart.panes.size());
  const auto shown = [&](std::size_t i) { return bool{chart.visible[i]}; };

  std::vector<ChartFact> facts;
  facts.reserve(series.size() + 1 + panes.size());
  const auto out = std::back_inserter(facts);
  std::ranges::transform(
      series | std::views::filter(shown), out,
      [](std::size_t i) -> ChartFact { return SeriesShown{.series = i}; });
  std::ranges::transform(
      series | std::views::filter(std::not_fn(shown)), out,
      [](std::size_t i) -> ChartFact { return SeriesHidden{.series = i}; });
  facts.emplace_back(WindowFact{.window = chart.window});
  std::ranges::transform(
      panes, out, [&](std::size_t p) { return pane_fact(p, chart.panes[p]); });
  return facts;
}

}  // namespace mov::view
