// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <string_view>

#include "mov/core/geo.hpp"
#include "mov/core/units.hpp"
#include "mov/view/station_ref.hpp"

/// Which stations stand at one place on the ground (docs/gui-design.md
/// section 4.7, decision 161).
///
/// There are three rules of "the same place", each for a question of its own:
///
/// | Rule | Measure | Question |
/// |---|---|---|
/// | at_one_place (here) | 100 m, on the ground | Which stations are of one
/// site? Details' "Also here". | | position_key (project_payload.hpp) | about 1
/// m | Which rings of project layers are drawn around each other? | |
/// stations_here (pick.hpp) | pixels, at the map's zoom | Which markers cover
/// each other, so that a click could mean any? |
namespace mov::view {

/// Stations as near as this stand at one place.
inline constexpr core::Length one_place =
    core::Length::in(100.0, core::LengthUnit::meter);

/// The farthest that NDBC's record of a CO-OPS gauge may stand from it: the
/// two networks round or survey its position each for itself.
inline constexpr core::Length twin_reach =
    core::Length::in(3000.0, core::LengthUnit::meter);

/// A station and where it is.
struct PlacedStation {
  StationRef ref;
  std::string_view name;
  core::Location at;
};

/// Whether `a` and `b`, two stations, stand at one place: within one_place of
/// each other, or, up to twin_reach, a CO-OPS gauge and the NDBC station that
/// bears its number ("8760721 - Pilottown, LA").
[[nodiscard]] bool at_one_place(const PlacedStation& a, const PlacedStation& b);

}  // namespace mov::view
