// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <compare>
#include <cstdint>

namespace mov::view {

/// The identity of a project layer (a file the user added), handed out by
/// the app's project layer list (docs/gui-design.md §4.2). It is not an
/// index: it stays the same while other layers are added and removed, so a
/// selection (view::StationRef) that names a layer's station never points
/// at another layer. Only the list that hands an id out gives it meaning.
class LayerId {
 public:
  explicit constexpr LayerId(std::uint32_t value) noexcept : value_{value} {}

  [[nodiscard]] constexpr std::uint32_t value() const noexcept {
    return value_;
  }

  friend constexpr auto operator<=>(LayerId, LayerId) = default;

 private:
  std::uint32_t value_;
};

}  // namespace mov::view
