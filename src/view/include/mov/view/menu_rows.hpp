// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <vector>

#include "mov/core/to_vector.hpp"
#include "mov/view/edit_effect.hpp"

/// What every menu of the Query tab shares (docs/gui-design.md section
/// 4.7): finding a row, choosing one, and the rows as QML lists them.
namespace mov::view {

/// The index of the first row of `rows` whose projection is `value`.
template <std::ranges::random_access_range Rows, class T,
          class Proj = std::identity>
[[nodiscard]] constexpr std::optional<std::size_t> row_of(const Rows& rows,
                                                          const T& value,
                                                          Proj proj = {}) {
  const auto found = std::ranges::find(rows, value, proj);
  if (found == std::ranges::end(rows)) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(found - std::ranges::begin(rows));
}

/// Chooses row `row` of a menu of `size` rows, held in `chosen` (an index,
/// or an optional one): `effect` when it changes, unchanged when it was
/// chosen, no_such_row when there is no such row.
template <class Chosen>
constexpr EditEffect choose_row(Chosen& chosen, std::size_t row,
                                std::size_t size, EditEffect effect) {
  if (row >= size) {
    return EditEffect::no_such_row;
  }
  if (chosen == row) {
    return EditEffect::unchanged;
  }
  chosen = row;
  return effect;
}

/// One row of a menu as the Query tab lists it: a label, and a detail line
/// (empty when there is none).
struct MenuRow {
  std::string label;
  std::string detail;
  friend bool operator==(const MenuRow&, const MenuRow&) = default;
};

/// A menu as the Query tab lists it: its rows, and the chosen one if any.
struct Menu {
  std::vector<MenuRow> rows;
  std::optional<std::size_t> chosen;
  friend bool operator==(const Menu&, const Menu&) = default;
};

/// The menu of `rows`, each labelled by `label` and detailed by `detail`
/// (projections to something a std::string is made from).
template <std::ranges::input_range Rows, class Label, class Detail>
[[nodiscard]] Menu menu_of(const Rows& rows, Label label, Detail detail,
                           std::optional<std::size_t> chosen) {
  return Menu{.rows = core::to_vector(
                  rows | std::views::transform([&](const auto& row) {
                    return MenuRow{
                        .label = std::string{std::invoke(label, row)},
                        .detail = std::string{std::invoke(detail, row)}};
                  })),
              .chosen = chosen};
}

/// A projection with no detail.
inline constexpr auto no_detail = [](const auto& /*row*/) {
  return std::string{};
};

}  // namespace mov::view
