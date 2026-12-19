// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/scale_bar.hpp"

#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

#include "mov/core/finite.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/view_scale.hpp"

namespace mov::view {

namespace {

/// Longer than any distance on the Earth (its circumference is 40,075 km):
/// keeps the round value well inside int64.
constexpr double longest_meters = 4.1e7;

struct UnitPair {
  ScaleUnit unit;
  core::LengthUnit length;
};

/// The largest 1, 2 or 5 x 10^n not above `count` (at least 1).
[[nodiscard]] std::int64_t round_down(double count) noexcept {
  std::int64_t power = 1;
  while (count >= static_cast<double>(power) * 10.0) {
    power *= 10;
  }
  for (const std::int64_t leading : {5, 2}) {
    if (count >= static_cast<double>(leading * power)) {
      return leading * power;
    }
  }
  return power;
}

}  // namespace

std::optional<ScaleBar> scale_bar(core::Length span, Pixels room,
                                  core::UnitSystem units) {
  const double meters = span.as(core::LengthUnit::meter);
  if (not core::is_finite(meters) or meters <= 0.0 or meters > longest_meters or
      room.value() == 0.0) {
    return std::nullopt;
  }
  const bool metric = units == core::UnitSystem::metric;
  const UnitPair large =
      metric ? UnitPair{.unit = ScaleUnit::kilometer,
                        .length = core::LengthUnit::kilometer}
             : UnitPair{.unit = ScaleUnit::mile,
                        .length = core::LengthUnit::statute_mile};
  const UnitPair small = metric ? UnitPair{.unit = ScaleUnit::meter,
                                           .length = core::LengthUnit::meter}
                                : UnitPair{.unit = ScaleUnit::foot,
                                           .length = core::LengthUnit::foot};
  const UnitPair& unit = span.as(large.length) >= 1.0 ? large : small;
  const double count = span.as(unit.length);
  if (count < 1.0) {
    return std::nullopt;
  }
  const std::int64_t value = round_down(count);
  const double fraction =
      core::Length::in(static_cast<double>(value), unit.length) / span;
  return ScaleBar{.value = value,
                  .unit = unit.unit,
                  .length = *Pixels::make(room.value() * fraction)};
}

std::string_view symbol(ScaleUnit unit) noexcept {
  switch (unit) {
    case ScaleUnit::meter:
      return "m";
    case ScaleUnit::kilometer:
      return "km";
    case ScaleUnit::foot:
      return "ft";
    case ScaleUnit::mile:
      return "mi";
  }
  return "";  // not an enumerator
}

std::string label(const ScaleBar& bar) {
  return std::format("{} {}", bar.value, symbol(bar.unit));
}

}  // namespace mov::view
