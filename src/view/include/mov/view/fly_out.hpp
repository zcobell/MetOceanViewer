// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "mov/view/camera_view.hpp"

/// The fly-out: where the discs of stations that lie on each other go around
/// the point they share, so that each can be seen and pressed
/// (docs/gui-design.md section 5.5, decision 154). Lengths and places are in
/// the map's logical pixels.
namespace mov::view {

/// The sizes the layout works with, at full scale.
namespace fly_out_size {
/// A disc's radius, its white rim included.
inline constexpr double disc = 13.0;
/// The least distance between two discs' centers.
inline constexpr double spacing = 32.0;
/// The radius of the ring of a few labelled discs, and of the first ring of
/// many.
inline constexpr double few = 54.0;
inline constexpr double first_ring = 56.0;
/// As many as have their names beside them; and as many as stand in one ring
/// before a second one is begun.
inline constexpr std::size_t labelled = 5;
inline constexpr std::size_t one_ring = 14;
/// A label: the gap to its disc, its height, and the least and the most of its
/// width.
inline constexpr double label_gap = 6.0;
inline constexpr double label_height = 26.0;
inline constexpr double label_least = 110.0;
inline constexpr double label_most = 240.0;
/// Between the wheel and the caption under it.
inline constexpr double caption_gap = 10.0;
/// The least the whole may shrink to: a disc of 9 px, as a gauge's marker
/// where its glyph first shows.
inline constexpr double least_scale = 9.0 / disc;
}  // namespace fly_out_size

enum class LabelSide : std::uint8_t { left, right };

/// One station's disc: the station at the same place in the list.
struct FlyOutSpot {
  ScreenPoint center;
  /// The side its label stands on, outward.
  LabelSide side;
  friend constexpr bool operator==(const FlyOutSpot&,
                                   const FlyOutSpot&) = default;
};

struct FlyOut {
  /// The middle of the discs: the shared point, or as near it as the room
  /// allows.
  ScreenPoint middle;
  /// How far the outermost discs' edge is from `middle`.
  double reach;
  double disc_radius;
  /// Clockwise: the labelled from the upper left; the rest from the top, ring
  /// by ring outward. So the arrow keys go round.
  std::vector<FlyOutSpot> spots;
  /// Every disc has its name beside it. If not, one caption under the discs
  /// names the disc pointed at.
  bool labelled;
  /// The widest a label may be on either side; 0 when not labelled.
  double left_label;
  double right_label;
  /// The caption's upper edge.
  double caption_top;
  friend bool operator==(const FlyOut&, const FlyOut&) = default;
};

/// The fly-out of `count` stations about `at`, inside `room`, the part of the
/// map no card covers. No two discs touch, and every disc, label and the
/// caption lies in `room`: near its edge the whole moves inward, and where many
/// need more than there is it shrinks. nullopt for fewer than two stations and
/// where even fly_out_size::least_scale is too large, for hundreds or a very
/// small window: the list shows those.
[[nodiscard]] std::optional<FlyOut> fly_out(std::size_t count, ScreenPoint at,
                                            const ScreenRect& room);

}  // namespace mov::view
