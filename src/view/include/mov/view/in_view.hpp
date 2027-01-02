// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <utility>

#include "mov/core/mercator.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/view/station_payload.hpp"

/// The Data panel's counts of the stations in view (docs/gui-design.md
/// sections 5.4 and 6.6): per station type, and per provider the stations
/// the map draws.
namespace mov::view {

/// How many of one payload's stations a view shows.
struct InViewCounts {
  /// Stations in view with each type, indexed by the type's enumerator,
  /// whether the type is shown or not: a row says what switching it on
  /// would draw. A station with two types counts in both.
  std::array<std::uint32_t, core::app_station_types.size()> by_type{};
  /// Stations in view that the map draws: those with a shown type, each
  /// once.
  std::uint32_t drawn = 0;

  [[nodiscard]] constexpr std::uint32_t of(core::StationType t) const noexcept {
    return by_type[static_cast<std::size_t>(t)];
  }

  friend constexpr bool operator==(const InViewCounts&,
                                   const InViewCounts&) = default;
};

/// The sum of the counts that are known; nullopt when none is.
template <std::ranges::input_range R>
  requires std::same_as<std::ranges::range_value_t<R>,
                        std::optional<std::uint32_t>>
[[nodiscard]] constexpr std::optional<std::uint32_t> sum_of_known(R&& counts) {
  return std::ranges::fold_left(
      std::forward<R>(counts), std::optional<std::uint32_t>{},
      [](std::optional<std::uint32_t> sum, std::optional<std::uint32_t> count) {
        return count ? sum.value_or(0) + *count : sum;
      });
}

/// The counts of `payload`'s stations inside `box` (closed; across the
/// antimeridian when the box crosses it), with `shown` the types the user
/// shows. O(sqrt(n) + k) for k stations in the box (PointIndex::for_each_in):
/// cheap enough for the GUI thread at the payload sizes of the catalogs.
[[nodiscard]] InViewCounts count_in_view(const StationPayload& payload,
                                         const core::MercatorBox& box,
                                         core::TypeSet shown);

}  // namespace mov::view
