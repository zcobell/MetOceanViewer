// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/view/country.hpp"
#include "mov/view/state_key.hpp"

/// Which of the Data panel's groups are open (docs/gui-design.md section
/// 6.6, decision 113): the open state the user gave a country's or a
/// network's row, remembered per user (`state/networkGroups`, section
/// 4.10). Apart from network_tree.hpp so the settings need not see the
/// network tables.
namespace mov::view {

/// The open state the user gave groups, by group key: true for open. A
/// group the map lacks has its default (NetworkTree::default_open), so a
/// network or country added later opens or not as a new one does. Keys of
/// groups the tree does not have (a later version's, or a kind of group
/// this version does not know) are kept as they are.
///
/// A group key is a kind, ':' and a name; group_key and network_group_key
/// make the ones this version has.
using GroupStates = std::map<std::string, bool, std::less<>>;

/// A country's group key: "country:US", or "country:international".
[[nodiscard]] constexpr std::string group_key(const Country& country) {
  return "country:" +
         std::visit(core::Overloaded{[](const CountryCode& code) {
                                       return std::string{code.view()};
                                     },
                                     [](International) {
                                       return std::string{"international"};
                                     }},
                    country);
}

/// The group key of the network whose provider token is `token`:
/// "network:noaa_coops".
[[nodiscard]] constexpr std::string network_group_key(std::string_view token) {
  return "network:" + std::string{token};
}

/// Whether `key` can be a group key, of any version: "<kind>:<name>", the
/// parts as is_state_name has them (the kind in lower case), at most
/// max_state_key characters in all.
[[nodiscard]] constexpr bool is_group_key(std::string_view key) noexcept {
  const std::size_t colon = key.find(':');
  return colon != std::string_view::npos and key.size() <= max_state_key and
         is_state_name(key.substr(0, colon), StateName::lower_case) and
         is_state_name(key.substr(colon + 1), StateName::any_case);
}

}  // namespace mov::view
