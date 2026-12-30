// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace mov::view {

/// How many stations and high-water marks lie on the selected one, without it.
struct MoreHere {
  std::size_t stations = 0;
  std::size_t marks = 0;
};

/// The map's accessible description, what a screen reader says after "Map": how
/// many stations the map draws in view ("1 station in view", "12 stations in
/// view"; left out while `drawn` is unknown, before the first count) and the
/// name of what is selected ("Selected: Pensacola"; left out without a
/// selection), joined by ". ". With others on its marker, "Selected: Pensacola,
/// 2 more stations here". Empty when both are left out.
[[nodiscard]] std::string map_description(
    std::optional<std::uint32_t> drawn,
    std::optional<std::string_view> selected, MoreHere more = {});

/// "1 more station here", "35 more marks here", and of both kinds "3 more
/// here"; empty for none.
[[nodiscard]] std::string more_here(MoreHere more);

}  // namespace mov::view
