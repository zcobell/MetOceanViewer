// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

namespace mov::view {

/// A compare member's place, A to F (decision 88; docs/chart-design.md
/// section 6.3). A member keeps its slot until it leaves, so its letter and
/// its color (`Tokens.compareSlots[slot.index()]`) follow the station,
/// never its rank.
class CompareSlot {
 public:
  static constexpr std::size_t count = 6;
  /// Every slot, A first: zipped with one thing for each slot.
  static const std::array<CompareSlot, count> all;

  /// The slot at `index`; nullopt from count on.
  [[nodiscard]] static constexpr std::optional<CompareSlot> make(
      std::size_t index) noexcept {
    if (index >= count) {
      return std::nullopt;
    }
    return CompareSlot{static_cast<std::uint8_t>(index)};
  }

  [[nodiscard]] constexpr std::size_t index() const noexcept { return index_; }

  /// 'A' for the first slot to 'F' for the last.
  [[nodiscard]] constexpr char letter() const noexcept {
    return static_cast<char>('A' + index_);
  }

  friend constexpr auto operator<=>(CompareSlot, CompareSlot) = default;

 private:
  explicit constexpr CompareSlot(std::uint8_t index) noexcept : index_{index} {}

  std::uint8_t index_;
};

// Outside the class: inside it the type is not complete yet.
inline constexpr std::array<CompareSlot, CompareSlot::count> CompareSlot::all =
    []<std::size_t... I>(std::index_sequence<I...>) {
      return std::array{CompareSlot{static_cast<std::uint8_t>(I)}...};
    }(std::make_index_sequence<CompareSlot::count>{});

}  // namespace mov::view
