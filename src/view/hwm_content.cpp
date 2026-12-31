// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/hwm_content.hpp"

#include <algorithm>
#include <optional>
#include <ranges>
#include <span>

#include "mov/core/hwm.hpp"
#include "mov/view/project_summary.hpp"

namespace mov::view {

std::optional<GeoBounds> bounds_of(std::span<const core::HighWaterMark> marks) {
  return std::ranges::fold_left(
      marks | std::views::transform([](const core::HighWaterMark& mark) {
        return std::optional{box_of(mark.location)};
      }),
      std::optional<GeoBounds>{},
      [](const auto& a, const auto& b) { return join(a, b); });
}

}  // namespace mov::view
