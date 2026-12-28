// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/compare_mark.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <vector>

#include "mov/core/mercator.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/view_scale.hpp"

namespace mov::view {

namespace {

/// letter_levels' "at one place", in world widths: the letter's radius at style
/// zoom 12, where the world is 2^12 times as wide as at 0.
constexpr double one_place =
    compare_sprite_size.value() / 2 / (world_pixels_at_zoom_0 * 4096.0);

}  // namespace

std::vector<std::size_t> letter_levels(
    std::span<const core::MercatorPoint> places) {
  std::vector<std::size_t> levels;
  levels.reserve(places.size());
  for (const core::MercatorPoint place : places) {
    const auto taken = [&](std::size_t level) {
      return std::ranges::any_of(
          std::views::iota(std::size_t{0}, levels.size()),
          [&](std::size_t other) {
            return levels[other] == level and
                   core::distance_in_mercator(places[other], place)
                           .world_widths() < one_place;
          });
    };
    std::size_t level = 0;
    while (taken(level)) {
      ++level;
    }
    levels.push_back(level);
  }
  return levels;
}

std::optional<StationRef> pick_letter(std::span<const CompareLetter> letters,
                                      core::MercatorPoint pointer,
                                      ViewScale scale) {
  const Pixels gauge = marker_radius(MarkerKind::gauge, scale.zoom());
  const double per_pixel = scale.world_widths_per_pixel();
  const double reach = compare_sprite_size.value() / 2 * per_pixel;
  const auto hit = [&](const CompareLetter& letter) {
    const PixelOffset offset = compare_letter_offset(gauge, letter.level);
    const double dx = pointer.x() - (letter.place.x() + (offset.x * per_pixel));
    const double dy = pointer.y() - (letter.place.y() + (offset.y * per_pixel));
    // Less the whole worlds between them: the shorter way round.
    return std::hypot(dx - std::round(dx), dy) <= reach;
  };
  const auto from_top = letters | std::views::reverse;
  const auto found = std::ranges::find_if(from_top, hit);
  return found != from_top.end() ? std::optional{found->station} : std::nullopt;
}

}  // namespace mov::view
