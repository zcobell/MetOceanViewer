// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

/// A compare member's choice made from the catalogs installed now
/// (docs/chart-design.md §6.3): view::start_member and view::relist_member,
/// given the catalogs they ask for. The one place in the compare code that
/// knows which catalogs a choice needs, so CompareSet names no provider
/// (decision 105).
namespace mov::app {

class StationLayers;

/// The choice `station` starts at.
[[nodiscard]] view::MemberChoice start_member(const StationLayers& catalogs,
                                              const view::StationRef& station);

/// `current` under the catalogs installed now; the same choice when they
/// change nothing for it, or when the catalog it needs is not installed.
[[nodiscard]] view::MemberChoice relist_member(
    const StationLayers& catalogs, const view::MemberChoice& current);

}  // namespace mov::app
