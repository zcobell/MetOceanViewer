// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

/// Where the time axis' labels stand (docs/chart-design.md section 7.1).
namespace mov::view {

/// Which of two labels of the time axis stays where they touch: the one listed
/// first here. The other way round than TickLabel (time_ticks.hpp), which ranks
/// the ticks among themselves before they are placed, the highest first.
enum class AxisLabelRank : std::uint8_t {
  now,   ///< "Now", under the line at now
  date,  ///< a day or more (TimeTick::names_date)
  time,  ///< a time of day
};

/// A label of the time axis, as wide as it is drawn. Pixels count from the
/// plot's left edge.
struct AxisLabelBox {
  /// Its tick, or the line at now.
  double center_px;
  double width_px;
  AxisLabelRank rank;
};

/// Where the centre of each label stands, one for one; nullopt for a label
/// that is left out. A label stands under its tick. One that would leave the
/// plot there moves just inside it. Two labels closer than `gap_px` do not
/// both stay: "Now" stays before any other and a date before a time of day, as
/// it does among the ticks (section 5.5), then a label under its tick before a
/// moved one, then the earlier one. A label that is wider than the plot or not
/// finite is left out. Total.
[[nodiscard]] std::vector<std::optional<double>> place_tick_labels(
    std::span<const AxisLabelBox> labels, double plot_width_px, double gap_px);

}  // namespace mov::view
