// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>

/// The keys of the on/off lists the settings remember (`state/networkGroups`,
/// group_states.hpp; `state/networkTypes`, type_states.hpp): what a key may
/// hold, so that a list in the settings file ("+key,-key") reads back as it
/// was written, and how much of a hand-edited one is taken.
namespace mov::view {

/// The most characters a key has.
inline constexpr std::size_t max_state_key = 80;
/// The most keys a list holds: far above the networks and types there are.
inline constexpr std::size_t max_state_keys = 1000;

/// Which ASCII letters a part of a key may have.
enum class StateName : std::uint8_t { lower_case, any_case };

/// Whether `name` can be a part of a key: not empty, only ASCII letters
/// (lower case only, for StateName::lower_case), digits, '_', '-' and '.'.
[[nodiscard]] constexpr bool is_state_name(std::string_view name,
                                           StateName letters) noexcept {
  return not name.empty() and std::ranges::all_of(name, [letters](char c) {
    return (c >= 'a' and c <= 'z') or (c >= '0' and c <= '9') or c == '_' or
           c == '-' or c == '.' or
           (letters == StateName::any_case and c >= 'A' and c <= 'Z');
  });
}

}  // namespace mov::view
