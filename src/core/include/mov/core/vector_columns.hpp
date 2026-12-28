// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include "mov/core/station_table.hpp"

namespace mov::core {

/// `table` with the speed and direction of its wind and its current after its
/// own columns, which keep their ColumnIndex. Model files hold components;
/// gauges report speed and direction (docs/phase6-design.md section 2.4).
///
/// | Components | Columns added |
/// |---|---|
/// | `wind_u`, `wind_v` | `wind_speed`, `wind_direction` |
/// | `current_u`, `current_v` | `current_speed`, `current_direction` |
/// | `x_wind`, `y_wind` | `wind_speed` |
/// | `sea_water_x_velocity`, `sea_water_y_velocity` | `current_speed` |
///
/// The last two pairs point along the axes of a projected grid (decision 28):
/// their speed is right, their direction from north is not known.
///
/// - Speed is in the u component's unit; v is converted to it. A pair adds
///   nothing unless both columns have a unit of speed, so a wind stress never
///   becomes a wind speed.
/// - Directions are in degrees clockwise from north, in [0, 360): where the
///   wind blows from, and where the current flows to.
/// - Where both components are zero there is no direction (Missing), and the
///   speed is 0.
/// - Where a component is Missing or Dry, so are speed and direction (Missing
///   wins).
/// - A column that the table has already is kept, not computed again, so
///   applying this twice changes nothing.
///
/// O(samples). Each column added takes as much memory as a component's.
[[nodiscard]] StationTable with_speed_and_direction(StationTable table);

}  // namespace mov::core
