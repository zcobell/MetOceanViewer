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
                            MoreHere more) {
  std::string text;
  if (drawn) {
    text = std::format("{} {} in view", *drawn,
                       *drawn == 1 ? "station" : "stations");
  }
  if (selected) {
    text += std::format("{}Selected: {}", text.empty() ? "" : ". ", *selected);
    if (const std::string others = more_here(more); not others.empty()) {
      text += ", " + others;
    }
  }
  return text;
}

std::string more_here(MoreHere more) {
  const std::size_t all = more.stations + more.marks;
  if (all == 0) {
    return {};
  }
  if (more.stations != 0 and more.marks != 0) {
    return std::format("{} more here", all);
  }
  return std::format("{} more {}{} here", all,
                     more.marks != 0 ? "mark" : "station", all == 1 ? "" : "s");
}

}  // namespace mov::view
