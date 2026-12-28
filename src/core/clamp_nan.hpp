// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Private to src/core: clamps for a statistic that rounding can push past its
// bound.

#pragma once

namespace mov::core::detail {

// Written as `v > hi ? hi : v` so that a NaN passes through to the finite
// check that follows instead of being replaced by the bound (std::min and
// std::max return the first argument when the comparison is false, which
// turns a NaN into a plausible number).
[[nodiscard]] constexpr double at_most(double v, double hi) noexcept {
  return v > hi ? hi : v;
}
[[nodiscard]] constexpr double at_least(double v, double lo) noexcept {
  return v < lo ? lo : v;
}

}  // namespace mov::core::detail
