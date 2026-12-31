// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <variant>

#include "mov/core/station_table.hpp"

namespace mov::view {

/// As a provider sent it; or it is the residual of two that are shown too.
struct FromProvider {
  friend constexpr bool operator==(FromProvider, FromProvider) = default;
};
/// A column of a file.
struct FromColumn {
  core::ColumnIndex column;
  friend constexpr bool operator==(FromColumn, FromColumn) = default;
};
/// Computed for display from two columns of a file (core::derived_columns). It
/// is drawn as they are, but no data export holds it: a file gets the two.
struct FromComponents {
  std::array<core::ColumnIndex, 2> columns;
  friend constexpr bool operator==(FromComponents, FromComponents) = default;
};

/// Where a series' values come from.
using SeriesOrigin = std::variant<FromProvider, FromColumn, FromComponents>;

[[nodiscard]] constexpr bool is_computed(const SeriesOrigin& origin) noexcept {
  return std::holds_alternative<FromComponents>(origin);
}

/// Whether `computed` is, from `column`: two series of one station.
[[nodiscard]] constexpr bool is_computed_from(
    const SeriesOrigin& computed, const SeriesOrigin& column) noexcept {
  const auto* const from = std::get_if<FromComponents>(&computed);
  const auto* const own = std::get_if<FromColumn>(&column);
  return from != nullptr and own != nullptr and
         std::ranges::contains(from->columns, own->column);
}

}  // namespace mov::view
