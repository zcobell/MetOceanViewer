// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <functional>
#include <map>
#include <string>
#include <string_view>

/// Which of the Data tab's groups are open (docs/gui-design.md section
/// 6.6, decision 113): the open state the user gave a country's or a
/// network's row, remembered per user (`state/networkGroups`, section
/// 4.10). Apart from network_tree.hpp so the settings need not see the
/// network tables.
namespace mov::view {

/// The open state the user gave groups, by group key: true for open. A
/// group the map lacks has its default (NetworkTree::default_open), so a
/// network or country added later opens or not as a new one does. Keys of
/// groups the tree no longer has are kept as they are, like favorites a
/// catalog lacks.
///
/// A group key is "country:" and a country code ("country:US"),
/// "country:international", or "network:" and the provider's token
/// ("network:noaa_coops"): is_group_key.
using GroupStates = std::map<std::string, bool, std::less<>>;

/// Whether `key` is a group key: "country:" and two ASCII capitals, or
/// "international"; or "network:" and a token of lower-case ASCII letters,
/// digits and '_' that starts with a letter.
[[nodiscard]] bool is_group_key(std::string_view key) noexcept;

}  // namespace mov::view
