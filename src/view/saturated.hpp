// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cmath>
#include <cstdint>

// The one saturating double-to-integer conversion of src/view's value axis
// and viewport (tick indices, millisecond counts). Private to the layer.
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

}  // namespace mov::view::detail
