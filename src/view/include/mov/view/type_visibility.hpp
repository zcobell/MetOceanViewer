// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>
#include <utility>

#include "mov/core/enum_table.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"

namespace mov::view {

/// How the view shows a station type (docs/gui-design.md section 5.2): the
/// name its Data panel row shows, and whether its layer is on when a session
/// starts (decision 70: every type is, except the CO-OPS prediction-only
/// stations). Which station has which type is core's (core::station_types);
/// only this is the view's.
struct StationTypeView {
  core::StationType type;
  std::string_view label;
  bool shown_by_default;
};

/// One row per type of core::app_station_types, in its order (checked below): a
/// new type is one more row here, beside its row of core's type table.
inline constexpr std::array station_type_views{
    StationTypeView{.type = core::StationType::coops_water_level,
                    .label = "Water level",
                    .shown_by_default = true},
    StationTypeView{.type = core::StationType::coops_met,
                    .label = "Meteorological",
                    .shown_by_default = true},
    StationTypeView{.type = core::StationType::coops_air_gap,
                    .label = "Air gap",
                    .shown_by_default = true},
    StationTypeView{.type = core::StationType::coops_predictions,
                    .label = "Tide predictions",
                    .shown_by_default = false},
    StationTypeView{.type = core::StationType::usgs_stream,
                    .label = "Stream gauges",
                    .shown_by_default = true},
    StationTypeView{.type = core::StationType::ndbc_buoy,
                    .label = "Buoys",
                    .shown_by_default = true},
    StationTypeView{.type = core::StationType::ndbc_fixed,
                    .label = "Fixed stations",
                    .shown_by_default = true},
};
static_assert(station_type_views.size() == core::app_station_types.size() and
                  core::indexed_by_enumerator(station_type_views,
                                              &StationTypeView::type),
              "station_type_views has one row per station type, in "
              "enumerator order");

/// The type's row of station_type_views.
[[nodiscard]] constexpr const StationTypeView& view_of(
    core::StationType t) noexcept {
  return station_type_views[static_cast<std::size_t>(std::to_underlying(t))];
}

/// Whether a station type's layer is on when a session starts.
[[nodiscard]] constexpr bool shown_by_default(core::StationType t) noexcept {
  return view_of(t).shown_by_default;
}

/// The types shown_by_default holds for: the shown types of a new session.
inline constexpr core::TypeSet default_shown_types = std::ranges::fold_left(
    core::app_station_types, core::TypeSet{},
    [](core::TypeSet shown, core::StationType t) {
      return shown_by_default(t) ? shown | core::TypeSet{t} : shown;
    });

}  // namespace mov::view
