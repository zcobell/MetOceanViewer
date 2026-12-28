// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/core/pair_moments.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <limits>
#include <optional>

#include "clamp_nan.hpp"
#include "mov/core/finite.hpp"

namespace mov::core {

bool moments_finite(const PairMoments& m) noexcept {
  return std::ranges::all_of(std::array{m.mean_x(), m.mean_y(), m.mean_e(),
                                        m.m2x(), m.m2y(), m.cxy(), m.m2e()},
                             is_finite);
}

// r^2 = (cxy / m2x) (cxy / m2y): the product of the two regression slopes,
// with no m2x m2y product to overflow or underflow. Clamped to 1: the exact
// value is at most 1, and the computed one can exceed it by the rounding of
// the accumulated moments, a few n ulps (asserted, then clamped).
std::optional<double> correlation_squared(const PairMoments& m) noexcept {
  if (m.n() < 3 or m.m2x() <= 0.0 or m.m2y() <= 0.0) {
    return std::nullopt;
  }
  const double r2 = (m.cxy() / m.m2x()) * (m.cxy() / m.m2y());
  [[maybe_unused]] const auto n = static_cast<double>(m.n());
  assert(not(r2 - 1.0 > 4.0 * n * std::numeric_limits<double>::epsilon()));
  return detail::at_most(r2, 1.0);
}

}  // namespace mov::core
