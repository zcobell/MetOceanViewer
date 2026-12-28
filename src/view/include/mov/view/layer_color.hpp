// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "mov/view/palette.hpp"

/// A project layer's color on the map and in the lists.
namespace mov::view {

/// A color the user chose: the same in the light and the dark theme, where a
/// palette slot has a color for each.
struct OwnColor {
  std::uint8_t red;
  std::uint8_t green;
  std::uint8_t blue;
  friend constexpr bool operator==(OwnColor, OwnColor) = default;
};

/// The color written "#rrggbb", in either case; nullopt for any other text.
[[nodiscard]] std::optional<OwnColor> parse_own_color(std::string_view text);
/// "#rrggbb", in lower case.
[[nodiscard]] std::string to_string(OwnColor color);

using LayerColor = std::variant<PaletteSlot, OwnColor>;

}  // namespace mov::view
