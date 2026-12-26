// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <functional>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <vector>

// Positions of a sequence ordered by a key, and the first occurrence of each
// key: what the harmonics file model sorts and checks for duplicates with
// (sources, dictionary names, rows, station ids).

namespace mov::core::detail {

/// 0, 1, ..., n - 1 ordered by key(i) under `less`; equivalent keys keep
/// their positions' order. (std::stable_sort is constexpr only from C++26,
/// so ties compare positions.)
template <class Key, class Less = std::ranges::less>
[[nodiscard]] constexpr std::vector<std::size_t> sorted_index(std::size_t n,
                                                              Key key,
                                                              Less less = {}) {
  std::vector<std::size_t> order(n);
  // libc++ has no std::ranges::iota.
  // NOLINTNEXTLINE(modernize-use-ranges)
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::ranges::sort(order, [&](std::size_t a, std::size_t b) {
    if (less(key(a), key(b))) {
      return true;
    }
    return not less(key(b), key(a)) and a < b;
  });
  return order;
}

/// The inverse of `order` over n positions: result[order[k]] == k. `order`
/// holds distinct positions below n (asserted below n), such as
/// sorted_index's result, or a subsequence of it, for the ranks within that
/// subsequence. Read only the positions `order` holds: the others are 0,
/// which is not a rank of theirs.
[[nodiscard]] constexpr std::vector<std::size_t> inverse_permutation(
    std::span<const std::size_t> order, std::size_t n) {
  std::vector<std::size_t> inverse(n);
  // A scatter: no standard algorithm writes through an index.
  for (std::size_t k = 0; k < order.size(); ++k) {
    assert(order[k] < n);
    inverse[order[k]] = k;
  }
  return inverse;
}

/// For each position, the earliest earlier position whose key is equivalent
/// under `less`; nullopt for a key's first occurrence.
template <class Key, class Less = std::ranges::less>
[[nodiscard]] constexpr std::vector<std::optional<std::size_t>>
first_occurrence(std::size_t n, Key key, Less less = {}) {
  const std::vector<std::size_t> order = sorted_index(n, key, less);
  std::vector<std::optional<std::size_t>> first(n);
  // Sorted, so equivalent keys form runs; a run's front is its earliest
  // position (sorted_index breaks ties by position). chunk_by tests only
  // neighbours, a <= b in sorted order, so not (a < b) means a ~ b.
  const auto not_ascending = [&](std::size_t a, std::size_t b) {
    return not less(key(a), key(b));
  };
  for (const auto run : order | std::views::chunk_by(not_ascending)) {
    for (const std::size_t later : run | std::views::drop(1)) {
      first[later] = run.front();
    }
  }
  return first;
}

/// The earliest position whose key equals `value`, given `order` from
/// sorted_index(n, key) with the default order.
template <class Key, class T>
[[nodiscard]] constexpr std::optional<std::size_t> find_sorted(
    const std::vector<std::size_t>& order, const T& value, Key key) {
  const auto found = std::ranges::lower_bound(order, value, {}, key);
  if (found == order.end() or key(*found) != value) {
    return std::nullopt;
  }
  return *found;
}

}  // namespace mov::core::detail
