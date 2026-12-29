// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <variant>

#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::view {

/// A high-water mark: its layer, and its place in the layer's file. The marks
/// of a layer never change, so the place stays valid for the layer's lifetime.
/// Not a StationRef: a mark has no series, so it is not compared, not a
/// favorite and not searched for (docs/phase6-design.md section 4.2).
struct MarkRef {
  LayerId layer;
  std::uint32_t mark;
  friend constexpr auto operator<=>(const MarkRef&, const MarkRef&) = default;
};

/// What the map lets one choose.
using Selected = std::variant<StationRef, MarkRef>;

/// The station of `selected`; nullopt for nothing and for a mark. By value:
/// what holds the selection may drop it while its reader works.
[[nodiscard]] inline std::optional<StationRef> selected_station(
    const std::optional<Selected>& selected) {
  const auto* const station =
      selected ? std::get_if<StationRef>(&*selected) : nullptr;
  return station != nullptr ? std::optional{*station} : std::nullopt;
}

/// The mark of `selected`; nullopt for nothing and for a station.
[[nodiscard]] constexpr std::optional<MarkRef> selected_mark(
    const std::optional<Selected>& selected) {
  const auto* const mark =
      selected ? std::get_if<MarkRef>(&*selected) : nullptr;
  return mark != nullptr ? std::optional{*mark} : std::nullopt;
}

}  // namespace mov::view
