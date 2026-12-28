// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Private to src/core: what its vector and great-circle code share.

#pragma once

#include <algorithm>
#include <cassert>
#include <cmath>
#include <span>
#include <vector>

#include "mov/core/detail/numeric.hpp"
#include "mov/core/sample.hpp"

namespace mov::core::detail {

/// op(a[i], b[i]) of every pair. The two are of one length.
template <class Op>
[[nodiscard]] std::vector<Sample> zip_samples(std::span<const Sample> a,
                                              std::span<const Sample> b,
                                              Op op) {
  assert(a.size() == b.size());
  std::vector<Sample> out(a.size());
  std::ranges::transform(a, b, out.begin(), op);
  return out;
}

/// The length of the vector (u, v) under the combine rule. A function object,
/// so that zip_samples can inline it.
inline constexpr auto speed_of = [](Sample u, Sample v) noexcept {
  return combine(u, v, [](double x, double y) { return std::hypot(x, y); });
};

/// angle(x, y) of the vector (u, v) under the combine rule. A zero vector
/// points nowhere: Missing.
template <class Angle>
[[nodiscard]] Sample direction_of(Sample u, Sample v, Angle angle) noexcept {
  if (u.value() == 0.0 and v.value() == 0.0) {
    return Sample{Missing{}};
  }
  return combine(u, v, angle);
}

/// Where the vector (east, north) points, in degrees clockwise from north, in
/// [0, 360). Precondition: it is not zero.
[[nodiscard]] inline double compass_bearing(double east,
                                            double north) noexcept {
  const double degrees = std::atan2(east, north) / radians_per_degree;
  const double turned = degrees < 0.0 ? degrees + 360.0 : degrees;
  // -1e-15 + 360 rounds to 360, and -0 must read as 0.
  return turned >= 360.0 or turned == 0.0 ? 0.0 : turned;
}

}  // namespace mov::core::detail
