// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "mov/core/hwm.hpp"
#include "mov/view/ring_step.hpp"
#include "mov/view/view_scale.hpp"

/// How big the map draws a station marker at each zoom (docs/gui-design.md
/// section 5.3). The map glue generates each style layer's radius
/// expression from the same table pick reads, so what is drawn and what is
/// picked cannot disagree. That holds between the stops too because the
/// glue writes the circle's radius and its stroke as linear interpolations
/// over the same stops (their sum is linear, as marker_radius is), and
/// MapLibre interpolates both linearly.
namespace mov::view {

/// What a station layer draws (docs/gui-design.md section 5.2, the draw
/// order): a filled circle for an observing station (CO-OPS gauges, USGS
/// sites, NDBC stations), an outlined circle for a CO-OPS prediction-only
/// station, a hollow square for a project station.
enum class MarkerKind : std::uint8_t { gauge, prediction, project };
inline constexpr std::array every_marker_kind{
    MarkerKind::gauge, MarkerKind::prediction, MarkerKind::project};

/// One stop of a radius table: the marker's radius at a style zoom. The
/// radius is what the marker covers, stroke included: a circle's outer
/// radius; for a project square, the disc inscribed in it, half its side,
/// so a click in a corner of the square is a near miss, not a hit. The map
/// glue subtracts the stroke for MapLibre's `circle-radius`.
struct RadiusStop {
  StyleZoom zoom;
  Pixels radius;
  friend constexpr bool operator==(const RadiusStop&,
                                   const RadiusStop&) = default;
};

namespace detail {

[[nodiscard]] constexpr RadiusStop stop(double zoom, double radius) noexcept {
  return RadiusStop{.zoom = *StyleZoom::make(zoom),
                    .radius = *Pixels::make(radius)};
}

// Tuned against the rendered markers, and still to be checked on real
// hardware (docs/gui-design.md section 9). Up to zoom 8 the markers stay
// small, the way the whole network reads at a glance. From zoom 9 a gauge
// is big enough to hold its provider's glyph (the map glue draws it from
// there), and at 12 it is the approved mockup's 22 px disc.
inline constexpr std::array gauge_radii{stop(0, 2.5), stop(4, 3.5),
                                        stop(8, 5),   stop(9, 9),
                                        stop(12, 11), stop(16, 12)};
inline constexpr std::array prediction_radii{stop(0, 2),    stop(4, 3),
                                             stop(8, 4),    stop(9, 7),
                                             stop(12, 8.5), stop(16, 9.5)};
inline constexpr std::array project_radii{stop(0, 3), stop(4, 4), stop(8, 5.5),
                                          stop(12, 7.5), stop(16, 9.5)};

}  // namespace detail

/// The radius table of a marker kind: stops in increasing zoom, radii never
/// shrinking as the zoom grows (no clustering, decision 64: markers shrink
/// as the map zooms out). The style's `["interpolate", ["linear"],
/// ["zoom"], z0, r0, z1, r1, ...]` is written from these stops.
[[nodiscard]] constexpr std::span<const RadiusStop> radius_stops(
    MarkerKind kind) noexcept {
  switch (kind) {
    case MarkerKind::gauge:
      return detail::gauge_radii;
    case MarkerKind::prediction:
      return detail::prediction_radii;
    case MarkerKind::project:
      break;
  }
  return detail::project_radii;
}

/// Whether a table is one radius_stops may return: at least one stop, zooms
/// strictly increasing, radii not decreasing.
[[nodiscard]] constexpr bool is_radius_table(
    std::span<const RadiusStop> stops) noexcept {
  return not stops.empty() and
         std::ranges::adjacent_find(
             stops, [](const RadiusStop& a, const RadiusStop& b) {
               return not(a.zoom < b.zoom) or b.radius < a.radius;
             }) == stops.end();
}
static_assert(std::ranges::all_of(every_marker_kind, [](MarkerKind k) {
  return is_radius_table(radius_stops(k));
}));

/// The radius at `zoom` of a table of `stops` (is_radius_table): interpolated
/// linearly in zoom, held at the first radius below the first stop and at the
/// last above the last, as MapLibre's linear interpolate does.
[[nodiscard]] constexpr Pixels radius_at(std::span<const RadiusStop> stops,
                                         StyleZoom zoom) noexcept {
  const auto above =
      std::ranges::upper_bound(stops, zoom, {}, &RadiusStop::zoom);
  if (above == stops.begin()) {
    return stops.front().radius;
  }
  if (above == stops.end()) {
    return stops.back().radius;
  }
  const RadiusStop& low = *(above - 1);
  const RadiusStop& high = *above;
  const double t = (zoom.value() - low.zoom.value()) /
                   (high.zoom.value() - low.zoom.value());
  // t is in [0, 1) and both radii are finite, so std::lerp stays between
  // them (it is monotonic and exact at the ends): finite, not negative.
  return *Pixels::make(std::lerp(low.radius.value(), high.radius.value(), t));
}

/// The radius the map draws a marker of `kind` at `zoom` with.
[[nodiscard]] constexpr Pixels marker_radius(MarkerKind kind,
                                             StyleZoom zoom) noexcept {
  return radius_at(radius_stops(kind), zoom);
}

/// How far a mark's class is from the middle of the eight: 0 for the two next
/// to it, 3 for the outer ones; 0 for a dry mark. A high-water mark is drawn
/// larger the farther it is, so that the size of an error does not rest on
/// color alone.
[[nodiscard]] constexpr std::size_t steps_from_middle(
    core::HwmCategory category) noexcept {
  constexpr std::size_t half = 4;
  const std::optional<std::size_t> index = core::class_index(category);
  if (not index) {
    return 0;
  }
  return *index < half ? half - 1 - *index : *index - half;
}

/// How much wider a mark of `category` is than one in the middle: a fifth for
/// each step, so that two neighboring classes are told apart next to each
/// other.
[[nodiscard]] constexpr double mark_growth(
    core::HwmCategory category) noexcept {
  return 1.0 + (0.2 * static_cast<double>(steps_from_middle(category)));
}

/// A mark's radius as a share of the largest one's, at every zoom: a key's
/// discs keep the map's proportions by it.
[[nodiscard]] constexpr double mark_size_share(
    core::HwmCategory category) noexcept {
  return mark_growth(category) / mark_growth(core::HwmCategory::bin7);
}

/// The radius table of a high-water mark, outline included. The base is a
/// project station's or less.
[[nodiscard]] constexpr std::array<RadiusStop, 5> mark_radius_stops(
    core::HwmCategory category) noexcept {
  constexpr std::array base{detail::stop(0, 2.5), detail::stop(4, 3),
                            detail::stop(8, 5), detail::stop(12, 6),
                            detail::stop(16, 7.5)};
  const double grown = mark_growth(category);
  std::array<RadiusStop, 5> stops = base;
  std::ranges::transform(base, stops.begin(), [grown](const RadiusStop& s) {
    return RadiusStop{.zoom = s.zoom,
                      .radius = *Pixels::make(s.radius.value() * grown)};
  });
  return stops;
}
static_assert(std::ranges::all_of(core::every_hwm_category,
                                  [](core::HwmCategory category) {
                                    return is_radius_table(
                                        mark_radius_stops(category));
                                  }));

/// The radius the map draws a mark of `category` at `zoom` with.
[[nodiscard]] constexpr Pixels mark_radius(core::HwmCategory category,
                                           StyleZoom zoom) noexcept {
  return radius_at(mark_radius_stops(category), zoom);
}

/// How much wider each ring of a nest is than the one inside it: a project
/// ring's stroke, 2 px where it is widest, and 1 px of gap.
inline constexpr Pixels ring_step_width = *Pixels::make(3);

/// How much wider than a ring that stands alone the ring of `step` is, at
/// every zoom.
[[nodiscard]] constexpr Pixels ring_widening(RingStep step) noexcept {
  return *Pixels::make(static_cast<double>(step.index()) *
                       ring_step_width.value());
}

/// The radius of a project station's ring at `step` of its nest.
[[nodiscard]] constexpr Pixels project_radius(StyleZoom zoom,
                                              RingStep step) noexcept {
  return *Pixels::make(marker_radius(MarkerKind::project, zoom).value() +
                       ring_widening(step).value());
}

}  // namespace mov::view
