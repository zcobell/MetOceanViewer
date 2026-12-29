// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstddef>
#include <limits>
#include <optional>

#include "mov/core/detail/numeric.hpp"

// The sums behind the statistics of a model against observations, of
// high-water marks (hwm_stats.hpp) and of series (skill.hpp) alike.

namespace mov::core {

/// A sum over pairs, or a number made from sums, is NaN or infinite: the
/// pairs held a non-finite or enormous value.
struct NonFiniteMoments {
  friend constexpr bool operator==(NonFiniteMoments,
                                   NonFiniteMoments) = default;
};

/// Running central moments of pairs, x = observed, y = modeled and
/// e = y - x, all in one unit of the caller's.
///
/// Holds n, the three means, and the "M2" sums about the means:
///   m2x = sum (x - mean_x)^2     m2y = sum (y - mean_y)^2
///   cxy = sum (x - mean_x)(y - mean_y)     m2e = sum (e - mean_e)^2
/// m2e could be derived (m2x - 2 cxy + m2y), but that subtracts large
/// numbers to get a small one, so it is carried and updated on its own.
///
/// Numerics. One pair is added with Welford's update; two sets are joined with
/// the pairwise formula of Chan, Golub and LeVeque (1983). Welford is the
/// pairwise formula with a one-element right operand, so a single operator+
/// serves both. Neither forms sum(x^2) - n mean^2, the textbook formula that
/// loses every digit when the data sit far from zero. Each M2 update adds a
/// non-negative term to a non-negative sum, so no cancellation.
///
/// Monoid. The identity is the default PairMoments (no pairs), exactly.
/// Joining is associative and commutative only up to rounding (about 1e-16
/// relative per join). The order is therefore part of the result: fold left
/// to right (std::accumulate, never std::reduce), which is deterministic.
/// operator== is true when every field is bit-identical (so -0.0 differs from
/// 0.0, and a NaN equals itself).
class PairMoments {
 private:
  // Every field in one place, no default member values: a constructor that
  // forgets one fails to compile (-Wmissing-field-initializers).
  struct Fields {
    std::size_t n;
    double mean_x;
    double mean_y;
    double mean_e;
    double m2x;
    double m2y;
    double cxy;
    double m2e;
  };

 public:
  /// The input of `of`, named so that x and y cannot be swapped by position.
  struct Pair {
    double x;
    double y;
  };

  constexpr PairMoments() noexcept : fields_{} {}  // the identity: no pairs

  /// One pair.
  [[nodiscard]] static constexpr PairMoments of(Pair p) noexcept {
    return PairMoments{Fields{.n = 1,
                              .mean_x = p.x,
                              .mean_y = p.y,
                              .mean_e = p.y - p.x,
                              .m2x = 0.0,  // the M2 sums of one pair are 0
                              .m2y = 0.0,
                              .cxy = 0.0,
                              .m2e = 0.0}};
  }

  /// The join. An operand without pairs leaves the other as it is, exactly.
  /// Otherwise the pairwise update, with w = nb / (na + nb) and
  /// c = na nb / (na + nb):
  ///   mean = mean_a + w (mean_b - mean_a)
  ///   M2   = M2_a + M2_b + c (mean_b - mean_a)^2
  /// and c dx dy for the cross sum cxy. A one-pair b is exactly Welford.
  [[nodiscard]] friend constexpr PairMoments operator+(
      const PairMoments& a, const PairMoments& b) noexcept {
    if (a.fields_.n == 0) {
      return b;
    }
    if (b.fields_.n == 0) {
      return a;
    }
    return PairMoments{pooled(a.fields_, b.fields_)};
  }

  /// How many pairs.
  [[nodiscard]] constexpr std::size_t n() const noexcept { return fields_.n; }
  [[nodiscard]] constexpr double mean_x() const noexcept {
    return fields_.mean_x;
  }
  [[nodiscard]] constexpr double mean_y() const noexcept {
    return fields_.mean_y;
  }
  [[nodiscard]] constexpr double mean_e() const noexcept {
    return fields_.mean_e;
  }
  [[nodiscard]] constexpr double m2x() const noexcept { return fields_.m2x; }
  [[nodiscard]] constexpr double m2y() const noexcept { return fields_.m2y; }
  [[nodiscard]] constexpr double cxy() const noexcept { return fields_.cxy; }
  [[nodiscard]] constexpr double m2e() const noexcept { return fields_.m2e; }

  /// Bit-for-bit: the monoid-identity law is checked with this.
  [[nodiscard]] friend constexpr bool operator==(
      const PairMoments& a, const PairMoments& b) noexcept {
    return std::bit_cast<Bytes>(a.fields_) == std::bit_cast<Bytes>(b.fields_);
  }

 private:
  static_assert(sizeof(Fields) == 8 * 8, "Fields has no padding");
  using Bytes = std::array<std::byte, sizeof(Fields)>;

  explicit constexpr PairMoments(const Fields& f) noexcept : fields_{f} {}

  // Both operands have pairs.
  [[nodiscard]] static constexpr Fields pooled(const Fields& a,
                                               const Fields& b) noexcept {
    const auto na = static_cast<double>(a.n);
    const auto nb = static_cast<double>(b.n);
    const double total = na + nb;
    const double w = nb / total;
    const double c = na * nb / total;
    const double dx = b.mean_x - a.mean_x;
    const double dy = b.mean_y - a.mean_y;
    const double de = b.mean_e - a.mean_e;
    return Fields{.n = a.n + b.n,
                  .mean_x = a.mean_x + (w * dx),
                  .mean_y = a.mean_y + (w * dy),
                  .mean_e = a.mean_e + (w * de),
                  .m2x = a.m2x + b.m2x + (c * dx * dx),
                  .m2y = a.m2y + b.m2y + (c * dy * dy),
                  .cxy = a.cxy + b.cxy + (c * dx * dy),
                  .m2e = a.m2e + b.m2e + (c * de * de)};
  }

  Fields fields_;
};

/// Whether every mean and sum is finite.
[[nodiscard]] constexpr bool moments_finite(const PairMoments& m) noexcept {
  return std::ranges::all_of(std::array{m.mean_x(), m.mean_y(), m.mean_e(),
                                        m.m2x(), m.m2y(), m.cxy(), m.m2e()},
                             detail::is_finite);
}

/// The squared correlation of x and y, in [0, 1] (NaN when a sum is not
/// finite). nullopt with fewer than three pairs, where it is always 1 and
/// says nothing, and when x or y varies too little to measure: not at all, or
/// with a sum of squares below the smallest normal number (a spread of about
/// 1e-154), which has lost the digits a quotient needs.
///
/// r^2 = (cxy / m2x) (cxy / m2y): the product of the two regression slopes,
/// with no m2x m2y product to overflow or underflow. The exact value is at
/// most 1, and the computed one can exceed it by the rounding of the
/// accumulated moments, a few n ulps (asserted, then clamped).
[[nodiscard]] constexpr std::optional<double> correlation_squared(
    const PairMoments& m) noexcept {
  constexpr double least_spread = std::numeric_limits<double>::min();
  if (m.n() < 3 or m.m2x() < least_spread or m.m2y() < least_spread) {
    return std::nullopt;
  }
  const double r2 = (m.cxy() / m.m2x()) * (m.cxy() / m.m2y());
  assert(not(r2 - 1.0 > 4.0 * static_cast<double>(m.n()) *
                            std::numeric_limits<double>::epsilon()));
  return detail::at_most(r2, 1.0);
}

}  // namespace mov::core
