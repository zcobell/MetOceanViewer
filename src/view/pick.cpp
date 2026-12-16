// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/pick.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "mov/core/mercator.hpp"
#include "mov/core/point_index.hpp"
#include "mov/view/marker.hpp"

namespace mov::view {

namespace {

/// Whether `a` is nearer than `b`, the lower feature first among equals.
[[nodiscard]] bool nearer(const core::Neighbor& a,
                          const core::Neighbor& b) noexcept {
  return a.distance < b.distance or
         (a.distance == b.distance and a.index < b.index);
}

/// The nearest feature of the layer within `reach` of `pointer`.
[[nodiscard]] std::optional<core::Neighbor> nearest_shown(
    const PickLayer& layer, core::MercatorPoint pointer,
    core::MercatorDistance reach) {
  const StationPayload& payload = layer.payload.get();
  if (layer.enabled.empty()) {
    return std::nullopt;
  }
  std::optional<core::Neighbor> best;
  payload.index().for_each_within(
      pointer, reach, [&](const core::Neighbor& candidate) {
        const bool shown =
            not(payload.types()[candidate.index] & layer.enabled).empty();
        if (shown and (not best or nearer(candidate, *best))) {
          best = candidate;
        }
      });
  return best;
}

}  // namespace

std::optional<Pick> pick(std::span<const PickLayer> layers,
                         core::MercatorPoint pointer, ViewScale scale,
                         Pixels tolerance) {
  const StyleZoom zoom = scale.zoom();
  for (std::size_t i = 0; i < layers.size(); ++i) {
    const core::MercatorDistance radius =
        scale.distance_of(marker_radius(layers[i].kind, zoom));
    if (const auto hit = nearest_shown(layers[i], pointer, radius)) {
      return Pick{.layer = i, .feature = hit->index};
    }
  }
  struct Nearest {
    Pick pick;
    core::MercatorDistance distance;
  };
  const core::MercatorDistance reach = scale.distance_of(tolerance);
  std::optional<Nearest> best;
  for (std::size_t i = 0; i < layers.size(); ++i) {
    const auto found = nearest_shown(layers[i], pointer, reach);
    // Strictly nearer only: a tie keeps the higher layer, met first.
    if (found and (not best or found->distance < best->distance)) {
      best = Nearest{.pick = {.layer = i, .feature = found->index},
                     .distance = found->distance};
    }
  }
  return best.transform([](const Nearest& n) { return n.pick; });
}

}  // namespace mov::view
