// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>

#include "mov/core/finite.hpp"

/// The room an axis gives its tick labels (docs/chart-design.md section 5.5
/// and 5.6), shared by the value ticks and the time ticks.
namespace mov::view {

/// An axis' length and the least distance between two of its ticks, both
/// in pixels. `ui` measures min_spacing_px from a sample label's extent
/// plus a gap. A plain aggregate: tick_intervals reads any pair of doubles.
struct TickSpace {
  double extent_px;
  double min_spacing_px;

  friend constexpr bool operator==(const TickSpace&,
                                   const TickSpace&) = default;
};

/// The most tick intervals an axis ever gets, whatever its space: a bound
/// on every tick loop.
inline constexpr std::size_t max_tick_intervals = 1000;

/// How many intervals of min_spacing_px fit in extent_px:
/// floor(extent_px / min_spacing_px), at most max_tick_intervals. 0 when
/// either is not finite or not positive, as before a label is measured.
/// Total.
[[nodiscard]] constexpr std::size_t tick_intervals(TickSpace space) noexcept {
  const double extent = space.extent_px;
  const double spacing = space.min_spacing_px;
  if (not core::is_finite(extent) or not core::is_finite(spacing) or
      not(extent > 0.0) or not(spacing > 0.0)) {
    return 0;
  }
  constexpr auto cap = static_cast<double>(max_tick_intervals);
  // Compared through extent / cap, which cannot overflow; past it the
  // quotient is below cap (at most cap by rounding), so the conversion
  // truncates a value that fits: floor, for a positive value.
  if (spacing <= extent / cap) {
    return max_tick_intervals;
  }
  return static_cast<std::size_t>(extent / spacing);
}

}  // namespace mov::view
