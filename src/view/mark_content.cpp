// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/mark_content.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <variant>

#include "mov/core/hwm.hpp"
#include "mov/core/sample.hpp"
#include "mov/view/project_summary.hpp"

namespace mov::view {

MarkSummary summarize(const MarkContent& content) {
  const auto is_dry = [](const core::HighWaterMark& mark) {
    return std::holds_alternative<core::Dry>(mark.modeled);
  };
  return MarkSummary{
      .marks = content.marks.size(),
      .dry = static_cast<std::size_t>(
          std::ranges::count_if(content.marks, is_dry)),
      .bounds = std::ranges::fold_left(
          content.marks |
              std::views::transform([](const core::HighWaterMark& mark) {
                return std::optional{box_of(mark.location)};
              }),
          std::optional<GeoBounds>{},
          [](const auto& a, const auto& b) { return join(a, b); })};
}

}  // namespace mov::view
