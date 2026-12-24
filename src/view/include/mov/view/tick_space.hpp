// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>

#include "mov/core/finite.hpp"

/// The room an axis gives its tick labels (docs/chart-design.md section 5.5
/// and 5.6), shared by the value ticks and the time ticks.
namespace mov::view {

/// An axis' length and the least distance between two of its ticks, both
/// in pixels. `ui` measures min_spacing_px from a sample label's extent
/// plus a gap. A plain aggregate: tick_intervals reads any pair of doubles.
struct TickSpace {
  double extent_px;
  double min_spacing_px;

  friend constexpr bool operator==(const TickSpace&,
                                   const TickSpace&) = default;
};

/// The most tick intervals an axis ever gets, whatever its space: a bound
/// on every tick loop.
inline constexpr std::size_t max_tick_intervals = 1000;

namespace detail {

/// A positive finite double as mantissa x 2^exponent, the mantissa in
/// [2^52, 2^53): exact, subnormals included.
struct Binary {
  std::uint64_t mantissa;
  int exponent;
};

[[nodiscard]] constexpr Binary binary_of(double positive) noexcept {
  constexpr std::uint64_t implicit_bit = std::uint64_t{1} << 52U;
  const auto bits = std::bit_cast<std::uint64_t>(positive);
  const auto biased = static_cast<int>(bits >> 52U);
  std::uint64_t mantissa = bits & (implicit_bit - 1U);
  if (biased != 0) {
    return {.mantissa = mantissa | implicit_bit, .exponent = biased - 1075};
  }
  int exponent = -1074;
  while (mantissa < implicit_bit) {  // a subnormal: at most 52 shifts
    mantissa <<= 1U;
    --exponent;
  }
  return {.mantissa = mantissa, .exponent = exponent};
}

}  // namespace detail

/// How many intervals of min_spacing_px fit in extent_px:
/// floor(extent_px / min_spacing_px), exactly, at most max_tick_intervals.
/// 0 when either is not finite or not positive, as before a label is
/// measured. Total.
[[nodiscard]] constexpr std::size_t tick_intervals(TickSpace space) noexcept {
  const double extent = space.extent_px;
  const double spacing = space.min_spacing_px;
  if (not core::is_finite(extent) or not core::is_finite(spacing) or
      not(extent > 0.0) or not(spacing > 0.0)) {
    return 0;
  }
  // In integers: a rounded quotient extent / spacing can round up to the
  // next integer, and in subnormals it is off by far more, so the
  // floating-point floor can count an interval that does not fit.
  // extent / spacing = (e / s) x 2^shift with e / s in (1/2, 2).
  const detail::Binary e = detail::binary_of(extent);
  const detail::Binary s = detail::binary_of(spacing);
  const int shift = e.exponent - s.exponent;
  if (shift > 10) {  // above 2^10 > max_tick_intervals
    return max_tick_intervals;
  }
  if (shift < -1) {  // below 1/2
    return 0;
  }
  // e << 10 < 2^63 and s << 1 < 2^54: no overflow.
  const std::uint64_t quotient =
      shift >= 0 ? (e.mantissa << static_cast<unsigned>(shift)) / s.mantissa
                 : e.mantissa / (s.mantissa << 1U);
  return static_cast<std::size_t>(
      std::min<std::uint64_t>(quotient, max_tick_intervals));
}

}  // namespace mov::view
