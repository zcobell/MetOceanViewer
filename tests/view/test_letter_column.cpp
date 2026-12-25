// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The letters at the lines' ends (docs/chart-design.md section 7.3): discs
// spread in a column.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_vector.hpp>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <random>
#include <ranges>
#include <vector>

#include "mov/core/to_vector.hpp"
#include "mov/test/must.hpp"
#include "mov/view/letter_column.hpp"

namespace view = mov::view;

namespace {

using Heights = std::vector<double>;

[[nodiscard]] Heights spread(const Heights& wanted, double pane = 140.0) {
  Heights at = mov::test::must(view::spread_labels(wanted, pane));
  REQUIRE(at.size() == wanted.size());
  return at;
}

/// The places nearest to `wanted` (least squares) that are `apart` px apart in
/// a pane of `pane` px, by another way than the code's: the min-max formula of
/// isotonic regression. Less the room of the letters above it, a letter of rank
/// r stands at the largest over j <= r of the smallest over k >= r of the mean
/// of ranks j to k, clamped into the pane.
[[nodiscard]] Heights least_moved(const Heights& wanted, double pane,
                                  double apart) {
  std::vector<std::size_t> order =
      mov::core::to_vector(std::views::iota(std::size_t{0}, wanted.size()));
  std::ranges::stable_sort(order, {}, [&](std::size_t i) { return wanted[i]; });
  const auto above = [&](std::size_t rank) {
    return apart * static_cast<double>(rank);
  };
  Heights z;
  for (std::size_t rank = 0; rank < order.size(); ++rank) {
    z.push_back(wanted[order[rank]] - above(rank));
  }
  const auto mean = [&z](std::size_t j, std::size_t k) {
    double sum = 0.0;
    for (std::size_t i = j; i <= k; ++i) {
      sum += z[i];
    }
    return sum / static_cast<double>(k - j + 1);
  };
  const double first = view::letter_disc_px / 2.0;
  const double last = std::max(first, pane - first - above(z.size() - 1));
  Heights at(wanted.size());
  for (std::size_t rank = 0; rank < z.size(); ++rank) {
    double best = -std::numeric_limits<double>::infinity();
    for (std::size_t j = 0; j <= rank; ++j) {
      double least = std::numeric_limits<double>::infinity();
      for (std::size_t k = rank; k < z.size(); ++k) {
        least = std::min(least, mean(j, k));
      }
      best = std::max(best, least);
    }
    at[order[rank]] = std::clamp(best, first, last) + above(rank);
  }
  return at;
}

using Catch::Matchers::Approx;

}  // namespace

TEST_CASE("a letter with room stands at its line's end", "[view][letters]") {
  CHECK(spread({}).empty());
  CHECK(spread({70.0}) == Heights{70.0});
  CHECK(spread({100.0, 20.0, 60.0}) == Heights{100.0, 20.0, 60.0});
  // Just far enough apart.
  CHECK(spread({50.0, 67.0}) == Heights{50.0, 67.0});
}

TEST_CASE("letters that would touch move apart by as much either way",
          "[view][letters]") {
  CHECK_THAT(spread({70.0, 72.0}), Approx(Heights{62.5, 79.5}));
  CHECK_THAT(spread({72.0, 70.0}), Approx(Heights{79.5, 62.5}));
  // The third is met by the pair and moves with it.
  CHECK_THAT(spread({70.0, 72.0, 80.0}), Approx(Heights{57.0, 74.0, 91.0}));
  // One far away stays.
  CHECK_THAT(spread({70.0, 72.0, 120.0}), Approx(Heights{62.5, 79.5, 120.0}));
}

TEST_CASE("letters at one height stand in the order given", "[view][letters]") {
  CHECK_THAT(spread({70.0, 70.0, 70.0}), Approx(Heights{53.0, 70.0, 87.0}));
  // The first and the third end alike, above the second.
  CHECK_THAT(spread({60.0, 61.0, 60.0}),
             Approx(Heights{43.0 + (1.0 / 3.0), 77.0 + (1.0 / 3.0),
                            60.0 + (1.0 / 3.0)}));
}

TEST_CASE("letters stay inside the pane", "[view][letters]") {
  CHECK(spread({0.0}) == Heights{7.5});
  CHECK(spread({140.0}) == Heights{132.5});
  CHECK_THAT(spread({1.0, 2.0}), Approx(Heights{7.5, 24.5}));
  CHECK_THAT(spread({139.0, 138.0}), Approx(Heights{132.5, 115.5}));
}

TEST_CASE("a short pane brings them closer, until they touch",
          "[view][letters]") {
  const Heights six(6, 48.0);
  // 96 px, the panel's second pane: 81 px between the outer two.
  const Heights at = spread(six, 96.0);
  CHECK_THAT(at.front(), Catch::Matchers::WithinAbs(7.5, 1e-9));
  CHECK_THAT(at[1] - at[0], Catch::Matchers::WithinAbs(81.0 / 5.0, 1e-9));
  CHECK_THAT(at.back(), Catch::Matchers::WithinAbs(88.5, 1e-9));
  // 90 px holds six that touch, and less does not.
  CHECK_THAT(spread(six, 90.0),
             Approx(Heights{7.5, 22.5, 37.5, 52.5, 67.5, 82.5}));
  CHECK(view::spread_labels(six, 89.0) == std::nullopt);
  CHECK(view::spread_labels(Heights{1.0}, 14.0) == std::nullopt);
  CHECK(view::spread_labels(Heights{1.0}, 0.0) == std::nullopt);
  // Nothing needs no room.
  CHECK(view::spread_labels(Heights{}, 0.0) == Heights{});
}

TEST_CASE("any letters are in order, apart, inside, and moved the least",
          "[view][letters]") {
  std::mt19937 random{20261225};  // NOLINT(cert-msc51-cpp): repeatable
  std::uniform_int_distribution<std::size_t> count_of{1, 6};
  for (int round = 0; round < 5'000; ++round) {
    const std::size_t count = count_of(random);
    // From discs that touch to more room than they need.
    std::uniform_real_distribution<double> pane_of{
        view::letter_disc_px * static_cast<double>(count), 200.0};
    const double pane = pane_of(random);
    std::uniform_real_distribution<double> height{-10.0, pane + 10.0};
    Heights wanted(count);
    // Whole pixels, so that some are equal.
    std::ranges::generate(wanted, [&] { return std::round(height(random)); });
    CAPTURE(wanted, pane);
    const Heights at = spread(wanted, pane);

    const double apart = count == 1
                             ? 0.0
                             : std::min(view::letter_spacing_px,
                                        (pane - view::letter_disc_px) /
                                            static_cast<double>(count - 1));
    constexpr double slack = 1e-9;
    for (std::size_t i = 0; i < count; ++i) {
      REQUIRE(at[i] >= (view::letter_disc_px / 2.0) - slack);
      REQUIRE(at[i] <= pane - (view::letter_disc_px / 2.0) + slack);
      for (std::size_t j = i + 1; j < count; ++j) {
        // Equal ones in the order given.
        const double down = at[j] - at[i];
        REQUIRE((wanted[i] <= wanted[j] ? down : -down) >= apart - slack);
      }
    }
    REQUIRE_THAT(
        at,
        Catch::Matchers::Approx(least_moved(wanted, pane, apart)).margin(1e-9));
  }
}
