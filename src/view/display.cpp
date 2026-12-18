// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/display.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/overloaded.hpp"

namespace mov::view {

std::vector<DisplayZone> zone_menu(std::span<const std::string> available) {
  std::vector<ZoneId> ids;
  ids.reserve(available.size());
  for (const std::string& text : available) {
    if (auto id = ZoneId::make(text)) {
      ids.push_back(*std::move(id));
    }
  }
  std::ranges::sort(ids);
  const auto [first, last] = std::ranges::unique(ids);
  ids.erase(first, last);
  // UTC first: the zone most data are recorded in. A rotate keeps the
  // rest in order.
  if (const auto utc = std::ranges::find_if(
          ids, [](const ZoneId& id) { return id.view() == "UTC"; });
      utc != ids.end()) {
    std::ranges::rotate(ids.begin(), utc, std::next(utc));
  }
  std::vector<DisplayZone> menu;
  menu.reserve(ids.size() + 1);
  menu.emplace_back(SystemZone{});
  std::ranges::move(ids, std::back_inserter(menu));
  return menu;
}

std::optional<std::size_t> zone_row(std::span<const DisplayZone> menu,
                                    const DisplayZone& zone) {
  const auto found = std::ranges::find(menu, zone);
  if (found == menu.end()) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(found - menu.begin());
}

std::string zone_label(const DisplayZone& zone, std::string_view system_id) {
  return std::visit(
      core::Overloaded{[system_id](SystemZone) {
                         return "System (" + std::string{system_id} + ")";
                       },
                       [](const ZoneId& id) { return std::string{id.view()}; }},
      zone);
}

}  // namespace mov::view
