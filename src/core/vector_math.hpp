// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Private to src/core: what its vector and great-circle code share.

#pragma once

#include <cmath>

#include "mov/core/sample.hpp"

namespace mov::core::detail {

/// The length of the vector (u, v) under the combine rule.
[[nodiscard]] inline Sample speed_of(Sample u, Sample v) noexcept {
  return combine(u, v, [](double x, double y) { return std::hypot(x, y); });
}

/// An angle in degrees in [-180, 180], as std::atan2 gives it, as a compass
/// bearing in [0, 360). -1e-15 + 360 rounds to 360, and -0 must read as 0.
[[nodiscard]] constexpr double compass_degrees(double degrees) noexcept {
  const double turned = degrees < 0.0 ? degrees + 360.0 : degrees;
  return turned >= 360.0 or turned == 0.0 ? 0.0 : turned;
}

}  // namespace mov::core::detail
