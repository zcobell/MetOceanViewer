// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <vector>

#include "mov/app/compare_set.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/geo.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// A compared station that has a place on the map: what MapMarks draws of it,
/// and MapPointer picks its letter by.
struct ComparedMark {
  MemberId id;
  view::StationRef station;
  core::Location at;
  view::CompareSlot slot;
  /// Its letter's place in the column of those at one place
  /// (view::letter_levels).
  std::size_t level;
};

/// The members of `set` with a place in `sources`, in slot order. A member
/// that no installed catalog and no project layer holds has none.
[[nodiscard]] std::vector<ComparedMark> compared_marks(const CompareSet& set,
                                                       StationSources sources);

}  // namespace mov::app
