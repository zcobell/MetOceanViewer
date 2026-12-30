// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/class_limits.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <expected>
#include <functional>
#include <ranges>
#include <tuple>
#include <variant>

#include "mov/core/hwm.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/units.hpp"

namespace mov::view {

namespace {

using Why = LimitProblem::Why;

/// The break that `limit` is, or why it is none.
[[nodiscard]] std::expected<core::Length, Why> break_of(const ClassLimit& limit,
                                                        core::MarkUnit unit) {
  using Break = std::expected<core::Length, Why>;
  return std::visit(
      core::Overloaded{[](core::Length exact) { return Break{exact}; },
                       [unit](const TypedLimit& typed) -> Break {
                         if (not typed.number) {
                           return std::unexpected{Why::no_number};
                         }
                         return core::checked_elevation(*typed.number,
                                                        core::length_unit(unit))
                             .transform_error([](core::ElevationError error) {
                               return error ==
                                              core::ElevationError::out_of_range
                                          ? Why::too_large
                                          : Why::no_number;
                             });
                       }},
      limit);
}

}  // namespace

ClassLimits limits_of(const core::ErrorClasses& classes, core::MarkUnit unit) {
  ClassLimits out{.unit = unit, .limits = {}};
  std::ranges::copy(classes.breaks(), out.limits.begin());
  return out;
}

std::expected<core::ErrorClasses, LimitProblem> classes_of(
    const ClassLimits& limits) {
  core::ErrorClasses::Breaks breaks{};
  // A loop: it ends at the first limit that is no height.
  for (std::size_t i = 0; i < breaks.size(); ++i) {
    const auto at = break_of(limits.limits[i], limits.unit);
    if (not at) {
      return std::unexpected{LimitProblem{.at = i, .why = at.error()}};
    }
    breaks[i] = *at;
  }
  if (const auto at = core::ErrorClasses::first_not_rising(breaks)) {
    return std::unexpected{LimitProblem{.at = *at, .why = Why::not_rising}};
  }
  // Heights that rise.
  return core::ErrorClasses::make(breaks).value();
}

int break_decimals(const core::ErrorClasses& classes, core::LengthUnit unit) {
  constexpr int most = 9;
  const auto is_enough = [&](int decimals) {
    const double steps = std::pow(10.0, decimals);
    std::array<double, std::tuple_size_v<core::ErrorClasses::Breaks>> rounded{};
    std::ranges::transform(
        classes.breaks(), rounded.begin(),
        [&](core::Length b) { return std::round(b.as(unit) * steps) / steps; });
    return std::ranges::adjacent_find(rounded, std::ranges::greater_equal{}) ==
               rounded.end() and
           std::ranges::equal(classes.breaks(), rounded,
                              [unit](core::Length b, double shown) {
                                return std::abs(b.as(unit) - shown) < 0.005;
                              });
  };
  const auto decimals = std::views::iota(1, most);
  const auto enough = std::ranges::find_if(decimals, is_enough);
  return enough != decimals.end() ? *enough : most;
}

}  // namespace mov::view
