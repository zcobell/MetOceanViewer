// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/dash.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>
#include <optional>
#include <span>

#include "mov/view/plot_series.hpp"

namespace mov::view {

std::optional<SwingTime> swing_time(const PlotSeries& series) {
  const std::span<const double> values = series.values();
  if (values.size() < 2) {
    return std::nullopt;
  }
  // In parts of the range, which itself may be more than a double holds.
  const auto [low, high] = std::ranges::minmax(values);
  const double half_range = (high / 2.0) - (low / 2.0);
  if (not(half_range > 0.0)) {
    return std::nullopt;
  }
  const double swings = std::transform_reduce(
      values.begin() + 1, values.end(), values.begin(), 0.0, std::plus{},
      [half_range](double to, double from) {
        return std::abs((to / 2.0) - (from / 2.0)) / half_range;
      });
  const SwingTime length = SwingTime{series.times().back().time_since_epoch()} -
                           SwingTime{series.times().front().time_since_epoch()};
  return length / swings;
}

}  // namespace mov::view
