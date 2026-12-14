// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <ranges>
#include <type_traits>
#include <utility>

namespace mov::core {

/// True when `table` is indexed by its enumerator: the i-th row, projected by
/// `proj`, is the enumerator whose underlying value is i, for every row. A
/// table that passes can be read with `table[std::to_underlying(e)]`. The
/// check says nothing about rows past the last one: pair it with a size check
/// against the last enumerator where a missing trailing row matters.
/// constexpr, for a static_assert next to the table.
template <std::ranges::sized_range R, class Proj = std::identity>
  requires std::is_enum_v<std::remove_cvref_t<
      std::indirect_result_t<Proj&, std::ranges::iterator_t<const R>>>>
[[nodiscard]] constexpr bool indexed_by_enumerator(const R& table,
                                                   Proj proj = {}) {
  const auto index_of = [&proj](const auto& row) {
    return static_cast<std::size_t>(std::to_underlying(std::invoke(proj, row)));
  };
  return std::ranges::equal(
      table, std::views::iota(std::size_t{0}, std::ranges::size(table)), {},
      index_of);
}

}  // namespace mov::core
