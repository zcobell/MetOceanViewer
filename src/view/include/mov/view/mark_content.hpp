// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/view/project_summary.hpp"

/// A layer of high-water marks (docs/phase6-design.md section 4.2).
namespace mov::view {

/// What a file of marks holds. Immutable, so that a layer shares it.
struct MarkContent {
  /// The file's name, without its folder ("gustav.csv"): a mark has none, and
  /// is told by its place in the file. The layer may be renamed; this stays.
  std::string file;
  std::vector<core::HighWaterMark> marks;
  core::MarkUnit unit;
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
