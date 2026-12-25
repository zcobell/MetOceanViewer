// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <optional>
#include <span>
#include <vector>

/// The letters at the ends of a compare chart's lines (docs/chart-design.md
/// section 7.3): a column of discs right of each pane.
namespace mov::view {

/// A disc's diameter, how far apart two discs' centres are where there is
/// room, and the width kept free for the column. A line that ends farther than
/// the column's width before the plot's right edge is not joined to its disc.
inline constexpr double letter_disc_px = 15.0;
inline constexpr double letter_spacing_px = 17.0;
inline constexpr double letter_column_px = 24.0;

/// Where the centre of each disc stands in a pane `pane_px` high, in pixels
/// from its top, one for one with `wanted`, the heights of the lines' ends:
///
/// - inside the pane, and no two closer than letter_spacing_px, or than what
///   the pane has room for, down to letter_disc_px, where they touch;
/// - in the order of the heights, equal ones in the order given, so two
///   letters whose lines end at one value never change places;
/// - and there moved as little as can be: the sum of the squared moves is the
///   least.
///
/// nullopt when the pane is too short for all of them even so. Precondition:
/// the heights are finite.
[[nodiscard]] std::optional<std::vector<double>> spread_labels(
    std::span<const double> wanted, double pane_px);

}  // namespace mov::view
