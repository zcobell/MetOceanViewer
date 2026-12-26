// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <numbers>
#include <optional>
#include <span>
#include <vector>

#include "mov/core/mercator.hpp"
#include "mov/view/letter_column.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/view_scale.hpp"

/// Where a compared station's letter stands on the map (docs/chart-design.md
/// section 7.3). The map glue writes the style from this and pick_letter reads
/// it, so what is drawn and what a click hits cannot disagree, as with the
/// markers' radii (marker.hpp).
namespace mov::view {

/// How far out from the marker a station's innermost ring starts. A ring is
/// drawn round a gauge's marker, the largest of the catalog markers, whatever
/// the station's kind.
inline constexpr Pixels ring_gap = *Pixels::make(2);
inline constexpr Pixels compare_ring_width = *Pixels::make(3);
/// From a gauge's marker to the outer edge of its member's ring.
inline constexpr Pixels compare_ring_end =
    *Pixels::make(ring_gap.value() + compare_ring_width.value());

/// The letter's disc, as large as the letters at the chart's line ends, and the
/// outline round it.
inline constexpr Pixels compare_disc_size = *Pixels::make(letter_disc_px);
inline constexpr Pixels compare_disc_outline = *Pixels::make(1.5);
/// The disc with its outline: what is drawn, and what a click hits.
inline constexpr Pixels compare_sprite_size =
    *Pixels::make(compare_disc_size.value() + 2 * compare_disc_outline.value());
/// How far beyond compare_ring_end the letter's center lies, up and to the
/// right at 45 degrees: the letter then clears the marker at every zoom, and
/// the label beside the station (MapStationLabel.qml).
inline constexpr Pixels compare_letter_distance = *Pixels::make(4);

/// A place on the screen from another, in logical pixels: x to the right, y
/// down.
struct PixelOffset {
  double x;
  double y;
  friend constexpr bool operator==(const PixelOffset&,
                                   const PixelOffset&) = default;
};

/// From a station to its letter's center, where a gauge's marker has
/// `gauge_radius`. Members at one place have a `level` each (letter_levels):
/// their letters stand in a column, each a disc's width above the one before,
/// so none is hidden, and none comes nearer the label. Linear in the radius,
/// so MapLibre's interpolation between the radius stops is this too.
[[nodiscard]] constexpr PixelOffset compare_letter_offset(
    Pixels gauge_radius, std::size_t level) noexcept {
  const double along = (gauge_radius.value() + compare_ring_end.value() +
                        compare_letter_distance.value()) /
                       std::numbers::sqrt2;
  return {
      .x = along,
      .y = -along - (static_cast<double>(level) * compare_sprite_size.value())};
}

/// The members' levels, one for one with `places`, in slot order: 0 for the
/// first at a place, and for another there the least that none before it has.
///
/// "At one place" is nearer than the letter's radius at the style zoom where a
/// gauge has its full glyph (12): some 170 m at the equator. A letter there
/// would cover more than half of the other. Networks often list one platform,
/// each with a position of its own. It does not depend on the zoom shown, so
/// no letter moves as the map zooms; far enough out, any two stations' marks
/// lie on each other.
[[nodiscard]] std::vector<std::size_t> letter_levels(
    std::span<const core::MercatorPoint> places);

/// A member's letter on the map.
struct CompareLetter {
  StationRef station;
  core::MercatorPoint place;
  std::size_t level;
};

/// The member whose letter's disc `pointer` is on; where two overlap, the later
/// one's, which is drawn on top. A letter is no larger for the pointer than it
/// looks: near one, the marker under the pointer is meant (pick).
[[nodiscard]] std::optional<StationRef> pick_letter(
    std::span<const CompareLetter> letters, core::MercatorPoint pointer,
    ViewScale scale);

}  // namespace mov::view
