// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/type_states.hpp"

#include <string>

#include "mov/core/provider/station_type.hpp"

namespace mov::view {

core::TypeSet saved_types(const TypeStates& saved, core::TypeSet defaults) {
  return core::TypeSet::where([&](core::StationType type) {
    const auto state = saved.find(core::to_token(type));
    return state != saved.end() ? state->second : defaults.contains(type);
  });
}

TypeStates with_shown(TypeStates saved, core::TypeSet shown) {
  for (const core::StationType type : core::every_station_type) {
    saved.insert_or_assign(std::string{core::to_token(type)},
                           shown.contains(type));
  }
  return saved;
}

}  // namespace mov::view
