// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <bit>
#include <compare>
#include <cstdint>
#include <limits>

/// Finite doubles as values: the checks every checked numeric type of the
/// core and the view makes (MercatorDistance, view::Pixels, ...), constexpr
/// on every supported toolchain. std::isfinite is not a constant expression
/// on Clang 20 with libstdc++ 14 (tests/core/test_toolchain_probe.cpp), and
/// GCC rejects any operation that produces NaN in a constant expression, so
/// the test works on the bit pattern.
namespace mov::core {

namespace detail {

static_assert(std::numeric_limits<double>::is_iec559 and
                  sizeof(double) == sizeof(std::uint64_t),
              "the bit-level helpers assume IEEE 754 binary64");

inline constexpr std::uint64_t double_sign_bit = std::uint64_t{1} << 63;
inline constexpr std::uint64_t double_exponent_mask = 0x7FF0'0000'0000'0000;

}  // namespace detail

/// True for every double except NaN and the infinities (all-ones exponent).
[[nodiscard]] constexpr bool is_finite(double v) noexcept {
  return (std::bit_cast<std::uint64_t>(v) & detail::double_exponent_mask) !=
         detail::double_exponent_mask;
}

/// v, except that -0.0 becomes +0.0, so values that compare equal have
/// equal bits.
[[nodiscard]] constexpr double without_negative_zero(double v) noexcept {
  return v == 0.0 ? 0.0 : v;
}

/// The order of two doubles that are finite and not -0.0, as a type that
/// holds one checked by is_finite and stored through without_negative_zero
/// compares: strong, since two such values are equal exactly when their
/// bits are. Precondition: neither is NaN, infinite or -0.0.
[[nodiscard]] constexpr std::strong_ordering compare_finite(double a,
                                                            double b) noexcept {
  if (a < b) {
    return std::strong_ordering::less;
  }
  if (b < a) {
    return std::strong_ordering::greater;
  }
  return std::strong_ordering::equal;
}

}  // namespace mov::core
