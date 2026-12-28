// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// STATIC_REQUIRE checks for mov/core/pair_moments.hpp: the monoid on dyadic
// data, where every sum is exact in binary and == is the right check.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <concepts>
#include <cstddef>
#include <type_traits>

#include "mov/core/pair_moments.hpp"

using mov::core::PairMoments;

namespace {

constexpr PairMoments a = PairMoments::of({.x = 1.0, .y = 2.0});
constexpr PairMoments b = PairMoments::of({.x = 3.0, .y = 6.0});
// Means that are dyadic in every grouping of a, b, c, d.
constexpr PairMoments c = PairMoments::of({.x = -4.0, .y = 0.5});
constexpr PairMoments d = PairMoments::of({.x = 8.0, .y = -0.25});

constexpr bool identity_is_exact(const PairMoments& m) {
  return PairMoments{} + m == m and m + PairMoments{} == m;
}

}  // namespace

TEST_CASE("PairMoments is a regular, cheap value",
          "[core][pair_moments][constexpr]") {
  STATIC_REQUIRE(std::regular<PairMoments>);
  STATIC_REQUIRE(std::is_nothrow_move_constructible_v<PairMoments>);
  STATIC_REQUIRE(std::is_trivially_copyable_v<PairMoments>);
  STATIC_REQUIRE(sizeof(PairMoments) == 8 * sizeof(double));
}

TEST_CASE("PairMoments has no raw-number constructor",
          "[core][pair_moments][constexpr]") {
  STATIC_REQUIRE_FALSE(std::is_constructible_v<PairMoments, double>);
  STATIC_REQUIRE_FALSE(std::is_constructible_v<PairMoments, double, double>);
  STATIC_REQUIRE_FALSE(std::is_invocable_v<decltype(PairMoments::of), double>);
}

TEST_CASE("PairMoments identity is exact, on both sides",
          "[core][pair_moments][constexpr]") {
  STATIC_REQUIRE(PairMoments{}.n() == 0);
  STATIC_REQUIRE(PairMoments{} + PairMoments{} == PairMoments{});
  STATIC_REQUIRE(identity_is_exact(a));
  STATIC_REQUIRE(identity_is_exact(a + b));
  // A negative zero keeps its sign: the identity adds nothing to it.
  STATIC_REQUIRE(identity_is_exact(PairMoments::of({.x = -0.0, .y = -0.0})));
  STATIC_REQUIRE(PairMoments::of({.x = -0.0, .y = 0.0}) !=
                 PairMoments::of({.x = 0.0, .y = 0.0}));
}

TEST_CASE("PairMoments::of is one pair", "[core][pair_moments][constexpr]") {
  constexpr PairMoments one = PairMoments::of({.x = 2.0, .y = 3.5});
  STATIC_REQUIRE(one.n() == 1);
  STATIC_REQUIRE(one.mean_x() == 2.0);
  STATIC_REQUIRE(one.mean_y() == 3.5);
  STATIC_REQUIRE(one.mean_e() == 1.5);
  STATIC_REQUIRE(one.m2x() == 0.0);
  STATIC_REQUIRE(one.m2y() == 0.0);
  STATIC_REQUIRE(one.cxy() == 0.0);
  STATIC_REQUIRE(one.m2e() == 0.0);
}

TEST_CASE("PairMoments of four pairs, by hand",
          "[core][pair_moments][constexpr]") {
  // x = 1, 3, -4, 8; y = 2, 6, 0.5, -0.25; e = 1, 3, 4.5, -8.25.
  constexpr PairMoments m = (a + b) + (c + d);
  STATIC_REQUIRE(m.n() == 4);
  STATIC_REQUIRE(m.mean_x() == 2.0);
  STATIC_REQUIRE(m.mean_y() == 2.0625);
  STATIC_REQUIRE(m.mean_e() == 0.0625);
  STATIC_REQUIRE(m.m2x() == 74.0);  // 1 + 1 + 36 + 36
  // The rest as sum(uv) - n mean(u) mean(v), exact here:
  STATIC_REQUIRE(m.m2y() == 40.3125 - (4.0 * 2.0625 * 2.0625));
  STATIC_REQUIRE(m.cxy() == 16.0 - (4.0 * 2.0 * 2.0625));
  STATIC_REQUIRE(m.m2e() == 98.3125 - (4.0 * 0.0625 * 0.0625));
}

TEST_CASE("PairMoments joins are associative and commutative on dyadic data",
          "[core][pair_moments][constexpr]") {
  // Groups of two, so every weight n_b / n is a power of two.
  constexpr PairMoments ab = a + b;
  constexpr PairMoments cd = c + d;
  constexpr PairMoments ac = a + c;
  constexpr PairMoments bd = b + d;
  STATIC_REQUIRE(a + b == b + a);
  STATIC_REQUIRE(ab + cd == cd + ab);
  STATIC_REQUIRE(ab + cd == ac + bd);
  // ((p + p) + (p + p)) + q against (p + p) + ((p + p) + q), where the
  // weights are 1/2, 1/2 and then the same pairs in another tree.
  constexpr PairMoments pp = a + a;
  STATIC_REQUIRE((pp + pp) + (pp + pp) == pp + pp + pp + pp);
}
