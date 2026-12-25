// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compared_marks.hpp"

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "mov/app/compare_set.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/view/compare_mark.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

std::vector<ComparedMark> compared_marks(const CompareSet& set,
                                         StationSources sources) {
  std::vector<ComparedMark> marks;
  std::vector<core::MercatorPoint> places;
  const CompareSet::Members& members = set.members();
  for (std::size_t i = 0; i < members.size(); ++i) {
    const std::optional<Member>& member = members[i];
    const std::optional<view::CompareSlot> slot = view::CompareSlot::make(i);
    if (not member or not slot) {
      continue;
    }
    view::StationRef station = view::station_of(member->choice);
    if (const std::optional<core::Location> at =
            facts_of(sources, station).at) {
      places.push_back(core::to_mercator(*at));
      marks.push_back({.id = member->id,
                       .station = std::move(station),
                       .at = *at,
                       .slot = *slot,
                       .level = 0});
    }
  }
  const std::vector<std::size_t> levels = view::letter_levels(places);
  for (std::size_t i = 0; i < marks.size(); ++i) {
    marks[i].level = levels[i];
  }
  return marks;
}

}  // namespace mov::app
