// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cmath>
#include <cstdint>
#include <limits>

// The saturating integer arithmetic of src/view's axes and viewport (tick
// indices, millisecond counts, local times). Private to the layer.
namespace mov::view::detail {

/// Where saturated_int64 stops: 2^60. Any bound up to 2^62 keeps i - 1,
/// i + 1 and first + count (count at most 1003 ticks) inside int64; 2^60
/// leaves room for one more such sum. Real inputs stay far inside: tick
/// indices below 2^51, durations below 2^55 ms.
inline constexpr double saturation_limit = 0x1.0p60;

/// `v` rounded to the nearest integer (half away from zero), saturated at
/// plus or minus 2^60 (NaN at +2^60): defined for every double.
///
/// C3's view::checked_count converts to an unsigned count and returns
/// nullopt out of range; it has no signed form. Once it lands, this
/// becomes its signed, saturating sibling beside it, not a second copy.
[[nodiscard]] inline std::int64_t saturated_int64(double v) noexcept {
  constexpr std::int64_t limit = std::int64_t{1} << 60;
  if (not(std::abs(v) < saturation_limit)) {
    return v < 0.0 ? -limit : limit;
  }
  return static_cast<std::int64_t>(std::llround(v));
}

/// a + b, saturated at int64's limits.
[[nodiscard]] constexpr std::int64_t saturated_sum(std::int64_t a,
                                                   std::int64_t b) noexcept {
  using Limits = std::numeric_limits<std::int64_t>;
  if (b > 0 and a > Limits::max() - b) {
    return Limits::max();
  }
  if (b < 0 and a < Limits::min() - b) {
    return Limits::min();
  }
  return a + b;
}

/// ceil(a / b) for b >= 1.
[[nodiscard]] constexpr std::int64_t ceil_div(std::int64_t a,
                                              std::int64_t b) noexcept {
  return (a / b) + (a % b > 0 ? 1 : 0);
}

}  // namespace mov::view::detail
