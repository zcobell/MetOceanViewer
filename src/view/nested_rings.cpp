// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/nested_rings.hpp"

#include <algorithm>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <numeric>
#include <ranges>
#include <span>
#include <vector>

#include "mov/view/project_payload.hpp"
#include "mov/view/ring_step.hpp"

namespace mov::view {

namespace {

/// A station, ordered by its position, then by its layer.
struct Placed {
  PositionKey at;
  std::uint32_t layer;
  std::uint32_t station;
  friend constexpr auto operator<=>(const Placed&, const Placed&) = default;
};

[[nodiscard]] std::vector<Placed> by_position(
    std::span<const ProjectPayload* const> shown) {
  std::vector<Placed> all;
  all.reserve(std::accumulate(
      shown.begin(), shown.end(), std::size_t{0},
      [](std::size_t n, const ProjectPayload* p) { return n + p->size(); }));
  // A loop: each layer adds its stations.
  for (std::uint32_t layer = 0; layer < shown.size(); ++layer) {
    std::ranges::transform(
        shown[layer]->position_keys(), std::views::iota(std::uint32_t{0}),
        std::back_inserter(all),
        [layer](PositionKey at, std::uint32_t station) {
          return Placed{.at = at, .layer = layer, .station = station};
        });
  }
  std::ranges::sort(all);
  return all;
}

/// The step of the layer that is `rank`th of `layers` at a position.
[[nodiscard]] std::optional<RingStep> step_of(std::size_t rank,
                                              std::size_t layers) {
  const std::size_t undrawn =
      layers - std::min(layers, std::size_t{RingStep::count});
  return rank < undrawn ? std::nullopt : RingStep::make(rank - undrawn);
}

}  // namespace

std::vector<LayerRings> nest_rings(
    std::span<const ProjectPayload* const> shown) {
  std::vector<LayerRings> rings(shown.size());
  if (shown.size() < 2) {
    return rings;  // no other layer: every station stands alone
  }
  const std::vector<Placed> all = by_position(shown);
  const auto same_position = [](const Placed& a, const Placed& b) {
    return a.at == b.at;
  };
  const auto same_layer = [](const Placed& a, const Placed& b) {
    return a.layer == b.layer;
  };
  // Loops: each position writes to the layers that have a station there.
  for (const auto here : all | std::views::chunk_by(same_position)) {
    auto layers = here | std::views::chunk_by(same_layer);
    const auto count = static_cast<std::size_t>(std::ranges::distance(layers));
    if (count < 2) {
      continue;
    }
    // The last of `count` layers is always drawn.
    const RingStep widest = step_of(count - 1, count).value_or(RingStep{});
    std::size_t rank = 0;
    for (const auto of_layer : layers) {
      const RingPlace place{.step = step_of(rank, count), .widest = widest};
      ++rank;
      for (const Placed& station : of_layer) {
        LayerRings& of = rings[station.layer];
        of.resize(shown[station.layer]->size());
        of[station.station] = place;
      }
    }
  }
  return rings;
}

}  // namespace mov::view
