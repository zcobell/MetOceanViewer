// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace mov::view {

/// The map's accessible description (docs/gui-design.md §5.6), what a
/// screen reader says after "Map": how many stations the map draws in view
/// ("1 station in view", "12 stations in view"; left out while `drawn` is
/// unknown, before the first count) and the selected station's name
/// ("Selected: Pensacola"; left out without a selection), joined by ". ".
/// Empty when both are left out.
[[nodiscard]] std::string map_description(
    std::optional<std::uint32_t> drawn,
    std::optional<std::string_view> selected);

}  // namespace mov::view
