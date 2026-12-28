// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace mov::view {

/// A color of the project palette (decision 56, docs/gui-design.md section
/// 6.1): `Tokens.projectPalette[slot.index()]`. The colors are the ui's;
/// which layer gets which slot is the view's (next_palette_slot).
class PaletteSlot {
 public:
  /// The palette's size: the length of `Tokens.projectPalette`, which
  /// tests/ui/test_tokens.cpp pins to this count.
  static constexpr std::size_t count = 8;

  /// The slot at `index`; nullopt from count on.
  [[nodiscard]] static constexpr std::optional<PaletteSlot> make(
      std::size_t index) noexcept {
    if (index >= count) {
      return std::nullopt;
    }
    return PaletteSlot{static_cast<std::uint8_t>(index)};
  }

  [[nodiscard]] constexpr std::size_t index() const noexcept { return index_; }

  friend constexpr auto operator<=>(PaletteSlot, PaletteSlot) = default;

 private:
  explicit constexpr PaletteSlot(std::uint8_t index) noexcept : index_{index} {}

  std::uint8_t index_;
};

/// The slot for a new project layer, given the slots of the layers there
/// are: the slot fewest of them use, the lowest of those.
[[nodiscard]] constexpr PaletteSlot next_palette_slot(
    std::span<const PaletteSlot> in_use) noexcept {
  std::array<std::size_t, PaletteSlot::count> uses{};
  for (const PaletteSlot slot : in_use) {
    ++uses[slot.index()];
  }
  // min_element returns the first of equal minima: the lowest slot.
  const auto fewest = std::ranges::min_element(uses);
  // A place in `uses`, so below count.
  // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
  return *PaletteSlot::make(static_cast<std::size_t>(fewest - uses.begin()));
}

}  // namespace mov::view
