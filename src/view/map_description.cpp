// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/map_description.hpp"

#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace mov::view {

std::string map_description(std::optional<std::uint32_t> drawn,
                            std::optional<std::string_view> selected,
                            std::size_t more) {
  std::string text;
  if (drawn) {
    text = std::format("{} {} in view", *drawn,
                       *drawn == 1 ? "station" : "stations");
  }
  if (selected) {
    text += std::format("{}Selected: {}", text.empty() ? "" : ". ", *selected);
    if (more > 0) {
      text += ", " + more_stations_here(more);
    }
  }
  return text;
}

std::string more_stations_here(std::size_t more) {
  return std::format("{} more {} here", more,
                     more == 1 ? "station" : "stations");
}

}  // namespace mov::view
