// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <string_view>

/// The properties of the map's features that mark a station as compared
/// (docs/chart-design.md section 7.3), spelled once: the app's MapMarks writes
/// them and the map's style (ui's StationStyle) reads them.
namespace mov::view::compare_feature {

/// The member's CompareSlot::letter, "A" to "F". The compare source's
/// features have it, and so do the selected and the hovered station's when
/// that station is a member: their rings then go outside the member's.
inline constexpr std::string_view letter = "letter";
/// Whether the member is the highlighted one, true or false; in the compare
/// source only.
inline constexpr std::string_view highlighted = "highlighted";
/// Which place the member's letter has in the column of those at one place
/// (view::letter_levels), a number from 0; in the compare source only.
inline constexpr std::string_view level = "level";

}  // namespace mov::view::compare_feature
