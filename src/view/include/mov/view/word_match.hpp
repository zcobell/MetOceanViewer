// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <ranges>
#include <string_view>

/// The app's one filter rule (docs/gui-design.md section 6.6): what
/// the user types is words, and a row matches when it holds every one of
/// them, anywhere and in any order.
namespace mov::view {

/// Whether `text` holds every word of `query` (split at spaces), each
/// anywhere in it: "noaa tide" and "tide noaa" both match "noaa co-ops tide
/// predictions". Both are folded by the caller; an empty query, or one of
/// spaces only, matches every text.
[[nodiscard]] constexpr bool matches_words(std::string_view text,
                                           std::string_view query) noexcept {
  // Of two spaces in a row the word between is empty, which every text holds.
  return std::ranges::all_of(
      query | std::views::split(' '), [text](const auto& word) {
        return text.contains(std::string_view{word.begin(), word.end()});
      });
}

}  // namespace mov::view
