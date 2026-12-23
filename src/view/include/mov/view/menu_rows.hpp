// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

#include "mov/core/to_vector.hpp"
#include "mov/view/edit_effect.hpp"

/// What every menu of the Details bar shares (docs/gui-design.md section
/// 4.7): finding a row, choosing one, the rows as QML lists them, in
/// groups, and the filter typed over them.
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

/// One row of a menu as the Details bar lists it: a label, a detail line
/// (empty when there is none), and the heading of its group (empty in a
/// menu without groups). A `dormant` row (a USGS series with no data in
/// usgs_current_within) sits in the last group, which the menu shows
/// closed.
struct MenuRow {
  std::string label;
  std::string detail;
  std::string group{};
  bool dormant = false;
  friend bool operator==(const MenuRow&, const MenuRow&) = default;
};

/// A menu as the Details bar lists it: its rows, each group's rows
/// together (groups_contiguous), and the chosen one if any.
struct Menu {
  std::vector<MenuRow> rows;
  std::optional<std::size_t> chosen;
  friend bool operator==(const Menu&, const Menu&) = default;
};

/// Whether each group of `rows` (by `group`, a projection) is one run, so
/// a list can head each group once.
template <std::ranges::forward_range Rows, class Group>
[[nodiscard]] constexpr bool groups_contiguous(const Rows& rows, Group group) {
  for (auto it = std::ranges::begin(rows); it != std::ranges::end(rows); ++it) {
    const auto& name = std::invoke(group, *it);
    const auto next = std::ranges::next(it);
    if (next != std::ranges::end(rows) and std::invoke(group, *next) != name and
        std::ranges::find(next, std::ranges::end(rows), name, group) !=
            std::ranges::end(rows)) {
      return false;
    }
  }
  return true;
}

/// The menu of `rows`, each labelled by `label`, detailed by `detail` and
/// grouped by `group` (projections to something a std::string is made
/// from).
template <std::ranges::input_range Rows, class Label, class Detail, class Group>
[[nodiscard]] Menu menu_of(const Rows& rows, Label label, Detail detail,
                           Group group, std::optional<std::size_t> chosen) {
  return Menu{.rows = core::to_vector(
                  rows | std::views::transform([&](const auto& row) {
                    return MenuRow{
                        .label = std::string{std::invoke(label, row)},
                        .detail = std::string{std::invoke(detail, row)},
                        .group = std::string{std::invoke(group, row)}};
                  })),
              .chosen = chosen};
}

/// A projection with no detail.
inline constexpr auto no_detail = [](const auto& /*row*/) {
  return std::string{};
};

/// Whether `text` holds every word of `query` (split at spaces), each
/// anywhere in it: how the menus' filter matches a row. Both are folded
/// by the caller (the app folds case and accents); an empty query, or one
/// of spaces only, matches every row.
[[nodiscard]] constexpr bool matches_words(std::string_view text,
                                           std::string_view query) noexcept {
  for (const auto word : query | std::views::split(' ')) {
    const std::string_view w{word.begin(), word.end()};
    if (not w.empty() and not text.contains(w)) {
      return false;
    }
  }
  return true;
}

}  // namespace mov::view
