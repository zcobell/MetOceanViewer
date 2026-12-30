// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

/// A high-water mark: its layer, and its place in the layer's file. The marks
/// of a layer never change, so the place stays valid for the layer's lifetime.
/// Not a StationRef: a mark has no series, so it is not compared, not a
/// favorite and not searched for.
struct MarkRef {
  LayerId layer;
  std::uint32_t mark;
  friend constexpr auto operator<=>(const MarkRef&, const MarkRef&) = default;
};

/// What the map lets one choose.
using Selected = std::variant<StationRef, MarkRef>;

/// The station of `selected`; nullopt for nothing and for a mark. By value:
/// what holds the selection may drop it while its reader works. Here and below
/// a visit, so that a third kind to choose says what it is to each.
[[nodiscard]] inline std::optional<StationRef> selected_station(
    const std::optional<Selected>& selected) {
  using Station = std::optional<StationRef>;
  constexpr core::Overloaded of{
      [](const StationRef& station) { return Station{station}; },
      [](const MarkRef&) { return Station{}; }};
  return selected ? std::visit(of, *selected) : Station{};
}

/// The mark of `selected`; nullopt for nothing and for a station.
[[nodiscard]] constexpr std::optional<MarkRef> selected_mark(
    const std::optional<Selected>& selected) {
  using Mark = std::optional<MarkRef>;
  constexpr core::Overloaded of{[](const StationRef&) { return Mark{}; },
                                [](const MarkRef& mark) { return Mark{mark}; }};
  return selected ? std::visit(of, *selected) : Mark{};
}

}  // namespace mov::view
