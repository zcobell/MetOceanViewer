// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/in_view.hpp"

#include <cstddef>
#include <cstdint>

#include "mov/core/mercator.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/view/station_payload.hpp"

namespace mov::view {

InViewCounts count_in_view(const StationPayload& payload,
                           const core::MercatorBox& box, core::TypeSet shown) {
  InViewCounts counts;
  const auto stations = payload.stations();
  payload.index().for_each_in(box, [&](std::uint32_t i) {
    const core::TypeSet types = stations[i].types;
    for (const core::StationType t : core::app_station_types) {
      if (types.contains(t)) {
        ++counts.by_type[static_cast<std::size_t>(t)];
      }
    }
    if (not(types & shown).empty()) {
      ++counts.drawn;
    }
  });
  return counts;
}

}  // namespace mov::view
