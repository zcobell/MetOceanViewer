// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The project palette slots (mov/view/palette.hpp).

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <stdexcept>
#include <vector>

#include "mov/view/palette.hpp"

namespace view = mov::view;

TEST_CASE("palette slots are 0 to 7", "[view][palette]") {
  constexpr auto index_of = [](view::PaletteSlot s) { return s.index(); };
  STATIC_REQUIRE(view::PaletteSlot::make(0).transform(index_of) ==
                 std::size_t{0});
  STATIC_REQUIRE(view::PaletteSlot::make(7).transform(index_of) ==
                 std::size_t{7});
  STATIC_REQUIRE(not view::PaletteSlot::make(8));
  STATIC_REQUIRE(view::PaletteSlot::make(2) < view::PaletteSlot::make(3));
}

namespace {

constexpr view::PaletteSlot slot(std::size_t i) {
  const auto made = view::PaletteSlot::make(i);
  if (not made) {
    throw std::out_of_range{"no such palette slot"};
  }
  return *made;
}

/// The slots of n layers added one after another.
constexpr std::vector<std::size_t> added(std::size_t n) {
  std::vector<view::PaletteSlot> layers;
  std::vector<std::size_t> out;
  for (std::size_t i = 0; i < n; ++i) {
    layers.push_back(view::next_palette_slot(layers));
    out.push_back(layers.back().index());
  }
  return out;
}

}  // namespace

TEST_CASE("layers take the palette slots in order", "[view][palette]") {
  STATIC_REQUIRE(view::next_palette_slot({}) == slot(0));
  STATIC_REQUIRE(std::ranges::equal(
      added(19), std::array<std::size_t, 19>{0, 1, 2, 3, 4, 5, 6, 7, 0, 1, 2, 3,
                                             4, 5, 6, 7, 0, 1, 2}));
}

TEST_CASE("a freed palette slot is taken next", "[view][palette]") {
  // Layers 0, 1 and 3 remain after 2 was removed.
  constexpr std::array kept{slot(0), slot(1), slot(3)};
  STATIC_REQUIRE(view::next_palette_slot(kept) == slot(2));
  // Every slot once and 5 twice: the lowest of the once-used.
  constexpr std::array full{slot(0), slot(1), slot(2), slot(3), slot(4),
                            slot(5), slot(5), slot(6), slot(7)};
  STATIC_REQUIRE(view::next_palette_slot(full) == slot(0));
  constexpr std::array crowded{slot(0), slot(0), slot(1), slot(2), slot(3),
                               slot(4), slot(5), slot(6), slot(7)};
  STATIC_REQUIRE(view::next_palette_slot(crowded) == slot(1));
}
