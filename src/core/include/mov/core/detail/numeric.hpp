// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <type_traits>

// Floating-point helpers that are constexpr on every supported toolchain.
// std::fabs and std::llround (P0533) are not constant expressions on Clang 20
// with libstdc++ 14 (tests/core/test_toolchain_probe.cpp), and GCC rejects
// any operation that produces NaN (inf - inf) in a constant expression. The
// helpers therefore work on the bit pattern, which is exact and branchless.

namespace mov::core::detail {

static_assert(std::numeric_limits<double>::is_iec559 and
                  sizeof(double) == sizeof(std::uint64_t),
              "the bit-level helpers assume IEEE 754 binary64");

inline constexpr std::uint64_t double_sign_bit = std::uint64_t{1} << 63;
inline constexpr std::uint64_t double_exponent_mask = 0x7FF0'0000'0000'0000;

/// True for every double except NaN and the infinities (all-ones exponent).
[[nodiscard]] constexpr bool is_finite(double v) noexcept {
  return (std::bit_cast<std::uint64_t>(v) & double_exponent_mask) !=
         double_exponent_mask;
}

/// True for any NaN (all-ones exponent, nonzero mantissa). Bit-level, so it
/// is exact in constant expressions on every compiler: MSVC mis-evaluates
/// ordered comparisons with NaN during constant evaluation.
[[nodiscard]] constexpr bool is_nan(double v) noexcept {
  const auto bits = std::bit_cast<std::uint64_t>(v);
  return (bits & double_exponent_mask) == double_exponent_mask and
         (bits & ~(double_exponent_mask | double_sign_bit)) != 0;
}

/// |v| with the sign bit cleared, so -0.0 becomes +0.0. A NaN stays a NaN.
[[nodiscard]] constexpr double magnitude(double v) noexcept {
  return std::bit_cast<double>(std::bit_cast<std::uint64_t>(v) &
                               ~double_sign_bit);
}

/// v rounded to the nearest integer, halves away from zero (like llround).
/// Precondition: v is finite and |v| < 2^62. Exact: the fraction is taken
/// after truncation, so no intermediate rounds.
[[nodiscard]] constexpr std::int64_t round_half_away(double v) noexcept {
  const auto truncated = static_cast<std::int64_t>(v);
  const double fraction = v - static_cast<double>(truncated);
  if (fraction >= 0.5) {
    return truncated + 1;
  }
  if (fraction <= -0.5) {
    return truncated - 1;
  }
  return truncated;
}

/// v, except that -0.0 becomes +0.0, so values that compare equal have
/// equal bits.
[[nodiscard]] constexpr double without_negative_zero(double v) noexcept {
  return v == 0.0 ? 0.0 : v;
}

/// The largest integer not above a finite v, like std::floor (which is not
/// a constant expression on every supported toolchain), except that -0.0
/// gives +0.0.
[[nodiscard]] constexpr double floor_of(double v) noexcept {
  // From 2^52 up in magnitude every double is an integer, and below it the
  // value fits an int64_t, whose conversion truncates toward zero.
  if (not(magnitude(v) < 0x1.0p52)) {
    return v;
  }
  const auto truncated = static_cast<double>(static_cast<std::int64_t>(v));
  return truncated > v ? truncated - 1.0 : truncated;
}

/// Degrees to radians: multiply an angle in degrees by this.
inline constexpr double radians_per_degree = std::numbers::pi / 180.0;

/// The correctly rounded square root of a finite v >= 0, bit for bit what
/// std::sqrt returns (IEEE 754 requires sqrt to round correctly), computed
/// with integers only so that it is a constant expression everywhere.
/// Digit-by-digit: v is m * 2^e with m an integer of 53 or 54 bits and e
/// even; q = floor(sqrt(m * 2^54)) has 54 bits, the 53 of the result and a
/// guard bit, and a nonzero remainder m * 2^54 - q^2 is the sticky bit.
/// sqrt(v) is q * 2^(e/2 - 27) before rounding. Each of the 54 steps brings
/// down two radicand bits; the remainder stays below 2q + 1 < 2^55. Zero
/// returns v, so -0.0 keeps its sign.
[[nodiscard]] constexpr double correctly_rounded_square_root(
    double v) noexcept {
  constexpr int mantissa_bits = 52;
  constexpr std::uint64_t hidden_bit = std::uint64_t{1} << mantissa_bits;
  constexpr int exponent_bias = 1023;
  if (v == 0.0) {
    return v;
  }
  const auto bits = std::bit_cast<std::uint64_t>(v);
  const auto biased = static_cast<int>(bits >> mantissa_bits);
  // v = m * 2^e, m normalized to [2^52, 2^53) (subnormals shifted up).
  std::uint64_t m = bits & (hidden_bit - 1);
  int e = 1 - exponent_bias - mantissa_bits;
  if (biased != 0) {
    m |= hidden_bit;
    e = biased - exponent_bias - mantissa_bits;
  }
  while (m < hidden_bit) {
    m <<= 1;
    --e;
  }
  if (e % 2 != 0) {  // make e even: m in [2^53, 2^54)
    m <<= 1;
    --e;
  }
  // The radicand m * 2^54 has its bit pairs 27..53 from m and 0..26 zero.
  std::uint64_t q = 0;
  std::uint64_t remainder = 0;
  for (int pair = 53; pair >= 0; --pair) {
    const std::uint64_t down =
        pair >= 27 ? (m >> ((2 * pair) - 54)) & 3U : std::uint64_t{0};
    remainder = (remainder << 2) | down;
    const std::uint64_t trial = (q << 2) | 1U;
    q <<= 1;
    if (remainder >= trial) {
      remainder -= trial;
      q |= 1U;
    }
  }
  // Round to nearest, ties to even (a square root is never a tie).
  const bool guard = (q & 1U) != 0;
  q >>= 1;  // [2^52, 2^53)
  if (guard and (remainder != 0 or (q & 1U) != 0)) {
    ++q;
  }
  // The result, q * 2^(e/2 - 26), is normal: sqrt of the least subnormal
  // is 2^-537. Adding q puts its mantissa in place and its hidden bit adds
  // one to the exponent field; a carry out of the mantissa (q = 2^53) adds
  // one more, as rounding up across a power of two should.
  const int result_biased = (e / 2) + 26 + exponent_bias;
  return std::bit_cast<double>(
      (static_cast<std::uint64_t>(result_biased - 1) << mantissa_bits) + q);
}

/// Not constexpr: calling it in a constant expression makes that expression
/// ill-formed, which is how square_root rejects a bad argument at compile
/// time.
inline void square_root_of_negative_or_non_finite() noexcept {}

/// The square root of a finite v >= 0, correctly rounded: std::sqrt at run
/// time and correctly_rounded_square_root, bit-identical, in a constant
/// expression (tests/core/test_geometry.cpp checks the two agree). A
/// negative or non-finite v is a precondition violation; in a constant
/// expression it does not compile.
[[nodiscard]] constexpr double square_root(double v) noexcept {
  // Not `if consteval`: clang-tidy 20's static analyzer dereferences the
  // missing condition of an `if consteval` when a report's path crosses it
  // and crashes (tests/core/test_geometry_constexpr.cpp, relaxed variant).
  if (std::is_constant_evaluated()) {
    if (not is_finite(v) or v < 0.0) {
      square_root_of_negative_or_non_finite();
    }
    return correctly_rounded_square_root(v);
  } else {
    return std::sqrt(v);
  }
}

}  // namespace mov::core::detail
