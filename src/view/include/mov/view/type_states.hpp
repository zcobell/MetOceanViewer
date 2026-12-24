// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <string_view>

#include "mov/core/provider/station_type.hpp"
#include "mov/view/state_key.hpp"

/// Which station types are switched on, remembered per user
/// (`state/networkTypes`; docs/gui-design.md sections 4.10 and 6.6, decision
/// 122).
namespace mov::view {

/// Each station type's switch as the user last had it, by the type's
/// network-qualified token ("ndbc.fixed", core::to_token): true for on. Both
/// states are kept, not only the types that are on, so a type the map lacks,
/// one a later version added, starts at its own default. Tokens no station
/// type has (a later version's) are kept as they are.
using TypeStates = std::map<std::string, bool, std::less<>>;

/// Whether `key` can be a station type's token, of any version:
/// "<network>.<type>" in lower case, at most max_state_key characters.
[[nodiscard]] constexpr bool is_type_key(std::string_view key) noexcept {
  const std::size_t dot = key.find('.');
  return dot != std::string_view::npos and key.size() <= max_state_key and
         is_state_name(key.substr(0, dot), StateName::lower_case) and
         is_state_name(key.substr(dot + 1), StateName::lower_case);
}
static_assert(std::ranges::all_of(core::station_type_table,
                                  [](const core::StationTypeInfo& row) {
                                    return is_type_key(row.token);
                                  }),
              "every station type's token can be saved");

/// The types on: each at its state in `saved`, or as in `defaults` when
/// `saved` lacks it.
[[nodiscard]] core::TypeSet saved_types(const TypeStates& saved,
                                        core::TypeSet defaults);

/// `saved` with every station type's state set from `shown`; the tokens no
/// station type has stay.
[[nodiscard]] TypeStates with_shown(TypeStates saved, core::TypeSet shown);

}  // namespace mov::view
