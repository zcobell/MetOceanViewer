// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <optional>
#include <span>
#include <string>
#include <vector>

#include "mov/core/hwm.hpp"
#include "mov/view/project_summary.hpp"

/// What a layer of high-water marks is made of.
namespace mov::view {

/// What a file of marks holds. Immutable, so that a layer shares it.
struct HwmContent {
  /// The file's name, without its folder ("gustav.csv"): a mark has none, and
  /// is told by its place in the file. The layer may be renamed; this stays.
  std::string file;
  std::vector<core::HighWaterMark> marks;
  core::MarkUnit unit;
  friend bool operator==(const HwmContent&, const HwmContent&) = default;
};

/// The box around `marks`; nullopt without one.
[[nodiscard]] std::optional<GeoBounds> bounds_of(
    std::span<const core::HighWaterMark> marks);

}  // namespace mov::view
