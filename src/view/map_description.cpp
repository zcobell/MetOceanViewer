// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/map_description.hpp"

#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace mov::view {

std::string map_description(std::optional<std::uint32_t> drawn,
                            std::optional<std::string_view> selected) {
  std::string text;
  if (drawn) {
    text = std::format("{} {} in view", *drawn,
                       *drawn == 1 ? "station" : "stations");
  }
  if (selected) {
    text += std::format("{}Selected: {}", text.empty() ? "" : ". ", *selected);
  }
  return text;
}

}  // namespace mov::view
