// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/time_steps.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <tuple>
#include <vector>

#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"

namespace mov::view {

std::vector<core::Time::duration> steps_of(std::span<const core::Time> times) {
  // The house's adjacent-pairs idiom (views::adjacent is not on the floor).
  return core::to_vector(std::views::zip(times, times | std::views::drop(1)) |
                         std::views::transform([](const auto& pair) {
                           const auto& [earlier, later] = pair;
                           return step_between(earlier, later);
                         }));
}

std::optional<core::Time::duration> upper_median(
    std::span<core::Time::duration> steps) noexcept {
  if (steps.empty()) {
    return std::nullopt;
  }
  const auto middle =
      steps.begin() + static_cast<std::ptrdiff_t>(steps.size() / 2);
  std::ranges::nth_element(steps, middle);
  return *middle;
}

std::optional<core::Time::duration> median_step(
    std::span<const core::Time> times) {
  std::vector<core::Time::duration> steps = steps_of(times);
  return upper_median(steps);
}

}  // namespace mov::view
