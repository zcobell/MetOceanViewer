// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// PairMoments on random data: the monoid's laws up to rounding, the data that
// defeat the textbook formula, and what is made of the sums.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <functional>
#include <numeric>
#include <random>
#include <ranges>
#include <span>
#include <vector>

#include "mov/core/pair_moments.hpp"
#include "series_ops_helpers.hpp"
#include "test_helpers.hpp"

using mov::core::correlation_squared;
using mov::core::moments_finite;
using mov::core::PairMoments;
using mov::test::near;

namespace {

using Pair = PairMoments::Pair;

std::vector<Pair> random_pairs(std::mt19937& rng, std::size_t n) {
  std::uniform_real_distribution<double> level{-3.0, 5.0};
  std::uniform_real_distribution<double> noise{-0.4, 0.4};
  std::vector<Pair> pairs(n);
  std::ranges::generate(pairs, [&] {
    const double x = level(rng);
    return Pair{.x = x, .y = (0.9 * x) + 0.2 + noise(rng)};
  });
  return pairs;
}

PairMoments fold(std::span<const Pair> pairs) {
  const auto each = pairs | std::views::transform(PairMoments::of);
  return std::accumulate(each.begin(), each.end(), PairMoments{}, std::plus{});
}

// Relative 1e-12, each field against its own scale: a mean may be near 0, and
// so may the cross sum.
bool agree(const PairMoments& a, const PairMoments& b) {
  const auto n = static_cast<double>(std::max<std::size_t>(a.n(), 1));
  const auto mean_near = [n](double u, double v, double m2) {
    const double scale =
        std::max({std::abs(u), std::abs(v), std::sqrt(m2 / n)});
    return std::abs(u - v) <= 1e-12 * scale;
  };
  return a.n() == b.n() and mean_near(a.mean_x(), b.mean_x(), a.m2x()) and
         mean_near(a.mean_y(), b.mean_y(), a.m2y()) and
         mean_near(a.mean_e(), b.mean_e(), a.m2e()) and
         near(a.m2x(), b.m2x()) and near(a.m2y(), b.m2y()) and
         near(a.m2e(), b.m2e()) and
         std::abs(a.cxy() - b.cxy()) <= 1e-12 * std::sqrt(a.m2x() * a.m2y());
}

}  // namespace

TEST_CASE("PairMoments: the monoid's laws on random pairs",
          "[core][pair_moments]") {
  std::mt19937 rng = mov::test::fixed_rng();
  std::uniform_int_distribution<std::size_t> size{0, 60};
  for (int trial = 0; trial < 300; ++trial) {
    const PairMoments a = fold(random_pairs(rng, size(rng)));
    const PairMoments b = fold(random_pairs(rng, size(rng)));
    const PairMoments c = fold(random_pairs(rng, size(rng)));
    CHECK(PairMoments{} + a == a);  // exact
    CHECK(a + PairMoments{} == a);
    CHECK(agree((a + b) + c, a + (b + c)));
    CHECK(agree(a + b, b + a));
  }
}

TEST_CASE("PairMoments: any split folds to the whole", "[core][pair_moments]") {
  std::mt19937 rng = mov::test::fixed_rng();
  const std::vector<Pair> pairs = random_pairs(rng, 1000);
  const std::span<const Pair> all{pairs};
  const PairMoments whole = fold(all);
  for (const std::size_t at : {0U, 1U, 2U, 500U, 999U, 1000U}) {
    CHECK(agree(whole, fold(all.first(at)) + fold(all.subspan(at))));
  }
}

TEST_CASE("PairMoments keeps its digits far from zero",
          "[core][pair_moments]") {
  // sum(x^2) - n mean^2 subtracts two numbers near 1e17, one ulp being 16;
  // the sum is n (n^2 - 1) / 12 = 82.5.
  std::vector<Pair> pairs(10);
  std::ranges::generate(pairs, [i = 0]() mutable {
    const double x = 1e8 + i++;
    return Pair{.x = x, .y = x + 0.5};
  });
  const PairMoments m = fold(pairs);
  CHECK(near(m.m2x(), 82.5));
  CHECK(near(m.cxy(), 82.5));
  CHECK(m.mean_e() == 0.5);
  CHECK(m.m2e() == 0.0);
}

TEST_CASE("correlation_squared exists from three pairs that vary",
          "[core][pair_moments]") {
  const std::array line{Pair{.x = 1.0, .y = 3.0}, Pair{.x = 2.0, .y = 5.0},
                        Pair{.x = 4.0, .y = 9.0}};
  CHECK(not correlation_squared(fold(std::span{line}.first(2))));
  CHECK(near(correlation_squared(fold(line)).value_or(-1.0), 1.0));
  const std::array flat_x{Pair{.x = 0.1, .y = 3.0}, Pair{.x = 0.1, .y = 5.0},
                          Pair{.x = 0.1, .y = 9.0}};
  CHECK(not correlation_squared(fold(flat_x)));
  const std::array flat_y{Pair{.x = 1.0, .y = 0.1}, Pair{.x = 2.0, .y = 0.1},
                          Pair{.x = 4.0, .y = 0.1}};
  CHECK(not correlation_squared(fold(flat_y)));
}

TEST_CASE("correlation_squared: a spread too small for its digits has none",
          "[core][pair_moments]") {
  // The sums of squares are subnormal and keep a few bits. This one gave 1.0,
  // where r^2 is 0.27.
  const std::array coarse{Pair{.x = 1e-161, .y = 1e150},
                          Pair{.x = 0.0, .y = -1e150},
                          Pair{.x = 0.0, .y = 1e150}, Pair{.x = 0.0, .y = 0.0}};
  CHECK(not correlation_squared(fold(coarse)));
  // A line; the rounded quotients gave far more than 1.
  const std::array line{
      Pair{.x = 1.0, .y = 1e-160}, Pair{.x = 2.0, .y = 2e-160},
      Pair{.x = 4.0, .y = 4e-160}, Pair{.x = 3.0, .y = 3e-160}};
  CHECK(not correlation_squared(fold(line)));
  // The smallest spread that is measured is a normal number.
  const std::array small{
      Pair{.x = 1.0, .y = 1e-153}, Pair{.x = 2.0, .y = 2e-153},
      Pair{.x = 4.0, .y = 4e-153}, Pair{.x = 3.0, .y = 3e-153}};
  CHECK(near(correlation_squared(fold(small)).value_or(-1.0), 1.0));
}

TEST_CASE("moments_finite sees an overflowed sum", "[core][pair_moments]") {
  const std::array enormous{Pair{.x = 1e200, .y = 0.0},
                            Pair{.x = -1e200, .y = 0.0}};
  CHECK(moments_finite(fold(std::span{enormous}.first(1))));
  CHECK(not moments_finite(fold(enormous)));
  CHECK(moments_finite(PairMoments{}));
}
