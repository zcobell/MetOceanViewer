// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/view_scale.hpp"

/// The map's scale bar (docs/gui-design.md §5.6): the longest round
/// distance that fits the room the bar has.
namespace mov::view {

/// The unit a scale bar reads in: kilometers or meters for metric, miles
/// or feet for English units.
enum class ScaleUnit : std::uint8_t { meter, kilometer, foot, mile };

/// What the bar shows: a round distance (1, 2 or 5 times a power of 10, in
/// `unit`) and the bar's length on screen.
struct ScaleBar {
  /// 1, 2 or 5 times a power of 10, at least 1.
  std::int64_t value;
  ScaleUnit unit;
  /// The length of `value` `unit`s on the map, at most the room given.
  Pixels length;
  friend constexpr bool operator==(const ScaleBar&, const ScaleBar&) = default;
};

/// The bar for a map where `span` is the ground distance across `room`
/// pixels (the map's toCoordinate at both ends of the room, and
/// distanceTo between them). The distance is the largest 1, 2 or 5 x 10^n
/// km (mi in English units) not longer than `span`, or, when `span` is
/// shorter than 1 km (1 mi), the same in m (ft). nullopt when `span` is
/// not positive and finite, is shorter than 1 m (1 ft) or longer than
/// 41,000 km (more than the Earth's circumference: no map spans it), or
/// `room` is 0.
[[nodiscard]] std::optional<ScaleBar> scale_bar(core::Length span, Pixels room,
                                                core::UnitSystem units);

/// The unit's symbol: "m", "km", "ft", "mi".
[[nodiscard]] std::string_view symbol(ScaleUnit unit) noexcept;

/// The bar's text, as the map shows it: "50 km", "200 ft".
[[nodiscard]] std::string label(const ScaleBar& bar);

}  // namespace mov::view
