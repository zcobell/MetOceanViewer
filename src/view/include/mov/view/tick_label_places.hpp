// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <optional>
#include <span>
#include <vector>

/// Where the time axis' labels stand (docs/chart-design.md section 7.1).
namespace mov::view {

/// A label of a time tick, as wide as it is drawn. Pixels count from the
/// plot's left edge.
struct TickLabelBox {
  /// Its tick.
  double center_px;
  double width_px;
  /// Names a day or more, not a time of day (TimeTick::names_date).
  bool names_date;
};

/// Where the centre of each label stands, one for one; nullopt for a label
/// that is left out. A label stands under its tick. One that would leave the
/// plot there moves just inside it. Two labels closer than `gap_px` do not
/// both stay: a date stays before a time of day, as it does among the ticks
/// (section 5.5), then a label under its tick before a moved one, then the
/// earlier one. A label that is wider than the plot or not finite is left
/// out. Total.
[[nodiscard]] std::vector<std::optional<double>> place_tick_labels(
    std::span<const TickLabelBox> labels, double plot_width_px, double gap_px);

}  // namespace mov::view
