// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compared_marks.hpp"

#include <cstddef>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/app/compare_set.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/compare_mark.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

std::vector<ComparedMark> compared_marks(const CompareSet& set,
                                         StationSources sources) {
  // None for a member that no catalog holds. The levels come of all the places.
  const auto mark_of =
      [sources](const auto& place) -> std::optional<ComparedMark> {
    const auto& [slot, member] = place;
    if (not member) {
      return std::nullopt;
    }
    view::StationRef station = view::station_of(member->choice);
    const std::optional<core::Location> at = facts_of(sources, station).at;
    if (not at) {
      return std::nullopt;
    }
    return ComparedMark{.id = member->id,
                        .station = std::move(station),
                        .at = *at,
                        .slot = slot,
                        .level = 0};
  };
  std::vector<ComparedMark> marks = core::filter_map(
      std::views::zip(view::CompareSlot::all, set.members()), mark_of);
  const std::vector<std::size_t> levels = view::letter_levels(core::to_vector(
      marks | std::views::transform([](const ComparedMark& mark) {
        return core::to_mercator(mark.at);
      })));
  for (auto&& [mark, level] : std::views::zip(marks, levels)) {
    mark.level = level;
  }
  return marks;
}

}  // namespace mov::app
