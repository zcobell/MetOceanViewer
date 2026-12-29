// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"
#include "mov/view/project_summary.hpp"

/// A layer of high-water marks (docs/phase6-design.md section 4.2).
namespace mov::view {

/// What a file of marks holds. Immutable, so that a layer shares it.
struct MarkContent {
  std::vector<core::HighWaterMark> marks;
  /// The unit of the file's heights, which the user states.
  core::LengthUnit unit;
  friend bool operator==(const MarkContent&, const MarkContent&) = default;
};

/// What a layer of marks is told by.
struct MarkSummary {
  std::size_t marks;
  /// Those the model leaves dry.
  std::size_t dry;
  /// None for a file without a mark.
  std::optional<GeoBounds> bounds;
  friend constexpr bool operator==(const MarkSummary&,
                                   const MarkSummary&) = default;
};
[[nodiscard]] MarkSummary summarize(const MarkContent& content);

}  // namespace mov::view
