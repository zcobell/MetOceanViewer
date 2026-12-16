// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>

#include "mov/core/provider/station_type.hpp"

namespace mov::view {

/// Whether a station type's layer is on when a session starts
/// (docs/gui-design.md section 5.2, decision 70): every type is, except the
/// CO-OPS prediction-only stations. Which station has which type is core's
/// (core::station_types); only this default is the view's.
[[nodiscard]] constexpr bool shown_by_default(core::StationType t) noexcept {
  // No default label: a new type does not compile until it is given one.
  switch (t) {
    case core::StationType::coops_water_level:
    case core::StationType::coops_met:
    case core::StationType::coops_air_gap:
    case core::StationType::usgs_stream:
    case core::StationType::ndbc_buoy:
    case core::StationType::ndbc_fixed:
      return true;
    case core::StationType::coops_predictions:
      break;
  }
  return false;
}

/// The types shown_by_default holds for: the shown types of a new session.
inline constexpr core::TypeSet default_shown_types = std::ranges::fold_left(
    core::every_station_type, core::TypeSet{},
    [](core::TypeSet shown, core::StationType t) {
      return shown_by_default(t) ? shown | core::TypeSet{t} : shown;
    });

}  // namespace mov::view
