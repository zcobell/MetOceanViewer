// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <vector>

#include "mov/core/finite.hpp"
#include "mov/core/time.hpp"

/// The chart's pixel columns over a time window (docs/chart-design.md
/// section 5.3, K14): the count of columns, the one conversion from a
/// floating width to a count, and the grid of column edges that decimation
/// summarizes between. Integer arithmetic only, so everything here is a
/// constant expression.
namespace mov::view {

/// The whole part of `x` as a count: nullopt for NaN, an infinity, a value
/// below zero, or one of 2^53 or more (from there on a double no longer
/// holds every integer). The one conversion from a floating width, spacing
/// ratio or tick number to an integer (docs/chart-design.md section 3.1):
/// it truncates, so a caller that wants the ceiling takes it first.
[[nodiscard]] constexpr std::optional<std::size_t> checked_count(
    double x) noexcept {
  constexpr double limit = 0x1p53;
  // is_finite first: MSVC mis-evaluates ordered comparisons with NaN in a
  // constant expression.
  if (not core::is_finite(x) or not(x >= 0.0) or not(x < limit)) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(x);
}

/// A number of pixel columns: 1 to 65,536 (a 16K display at a device pixel
/// ratio of 4 is 61,440).
class Columns {
 public:
  static constexpr std::size_t min_count = 1;
  static constexpr std::size_t max_count = 65'536;

  /// nullopt outside [min_count, max_count].
  [[nodiscard]] static constexpr std::optional<Columns> make(
      std::size_t n) noexcept {
    if (n < min_count or n > max_count) {
      return std::nullopt;
    }
    return Columns{n};
  }

  /// n moved into [min_count, max_count].
  [[nodiscard]] static constexpr Columns clamped(std::size_t n) noexcept {
    return Columns{std::clamp(n, min_count, max_count)};
  }

  [[nodiscard]] constexpr std::size_t count() const noexcept { return n_; }

  friend constexpr std::strong_ordering operator<=>(Columns, Columns) = default;
  friend constexpr bool operator==(Columns, Columns) = default;

 private:
  explicit constexpr Columns(std::size_t n) noexcept : n_{n} {}

  std::size_t n_;
};

/// The columns that cover a window: [k q, (k + 1) q) for the integers k
/// whose column meets the window, where q = ceil(span / n) milliseconds
/// (at least 1). The edges sit at absolute multiples of q, never on the
/// window's start, so a pan at a fixed span keeps every column it does not
/// push out (no shimmer), and a column's summary can be kept between frames.
///
/// The first column holds the window's start and the last its final instant,
/// so the columns cover [edge(0), edge(size())), which holds the window and
/// may reach up to one column beyond it at each end; a caller that must not
/// look past the window clips. There are at most n + 1 columns: a window of
/// n q milliseconds that starts between two edges meets n + 1 of them.
///
/// Total for every window and count: an edge beyond Time's range saturates
/// at its limit (only the first and the last edge can), and every column is
/// a non-empty TimeRange even then.
class ColumnGrid {
 public:
  [[nodiscard]] static constexpr ColumnGrid make(core::TimeRange window,
                                                 Columns n) noexcept {
    const std::int64_t begin = window.begin().time_since_epoch().count();
    const std::int64_t end = window.end().time_since_epoch().count();
    // end - begin is in [1, 2^64 - 1]: exact in unsigned arithmetic.
    const std::uint64_t span =
        static_cast<std::uint64_t>(end) - static_cast<std::uint64_t>(begin);
    const std::uint64_t columns = n.count();
    const std::uint64_t q =
        (span / columns) + (span % columns != 0 ? 1U : 0U);  // >= 1
    const std::int64_t first = floor_div(begin, q);
    const std::int64_t past = ceil_div(end, q);
    // past - first < span / q + 2 <= n + 2: small, so the difference of two
    // int64 values cannot overflow.
    return ColumnGrid{q, first, static_cast<std::size_t>(past - first)};
  }

  /// The number of columns, 1 to n + 1.
  [[nodiscard]] constexpr std::size_t size() const noexcept { return size_; }

  /// Edge j of 0 to size(): column j is [edge(j), edge(j + 1)). Edges
  /// increase strictly. A j past size() gives the last edge.
  [[nodiscard]] constexpr core::Time edge(std::size_t j) const noexcept {
    const auto k = first_ + static_cast<std::int64_t>(std::min(j, size_));
    return core::Time{std::chrono::milliseconds{saturated_product(k, q_)}};
  }

  /// Column j of 0 to size() - 1. A j past the last column gives the last.
  [[nodiscard]] constexpr core::TimeRange column(std::size_t j) const noexcept {
    const std::size_t c = std::min(j, size_ - 1);
    // Edges increase strictly, so the range is never empty.
    return *core::TimeRange::make(edge(c), edge(c + 1));
  }

  /// q, the length of every column but a saturated end one. Saturates at
  /// Time::duration::max() for a window of more than 2^63 ms over at most
  /// two columns (292 million years), where it is only a bound.
  [[nodiscard]] constexpr core::Time::duration column_duration()
      const noexcept {
    return core::Time::duration{q_ > int64_max ? int64_max
                                               : static_cast<std::int64_t>(q_)};
  }

  /// For each edge, the index of the first time at or after it (as
  /// core::index_window's lo): size() + 1 indices, so column j's samples
  /// are [result[j], result[j + 1]), an empty column has equal ends, and the
  /// first and last index bound the samples the columns cover. `times`
  /// increase strictly (TimeSeries, PlotSeries).
  ///
  /// A binary search for the first edge, then a galloping search from each
  /// answer for the next: O(log k) for a column of k samples, in memory the
  /// last search touched. (A binary search over the whole series per edge
  /// misses the cache on most probes: at 2,560 columns of a year of minutes
  /// it took about half the kernel's frame.)
  [[nodiscard]] constexpr std::vector<std::size_t> sample_edges(
      std::span<const core::Time> times) const {
    std::vector<std::size_t> out;
    out.reserve(size_ + 1);
    out.push_back(static_cast<std::size_t>(
        std::ranges::lower_bound(times, edge(0)) - times.begin()));
    for (std::size_t j = 1; j <= size_; ++j) {
      out.push_back(galloped_lower_bound(times, out.back(), edge(j)));
    }
    return out;
  }

  friend constexpr bool operator==(const ColumnGrid&,
                                   const ColumnGrid&) = default;

 private:
  static constexpr std::int64_t int64_max =
      std::numeric_limits<std::int64_t>::max();
  static constexpr std::int64_t int64_min =
      std::numeric_limits<std::int64_t>::min();

  constexpr ColumnGrid(std::uint64_t q, std::int64_t first,
                       std::size_t size) noexcept
      : q_{q}, first_{first}, size_{size} {}

  /// The first index from `from` on whose time is not before t, when every
  /// time before `from` is: probes from, from + 1, from + 3, from + 7, ...
  /// (steps doubling) until a time is not before t, then a binary search
  /// inside the last step.
  [[nodiscard]] static constexpr std::size_t galloped_lower_bound(
      std::span<const core::Time> times, std::size_t from,
      core::Time t) noexcept {
    std::size_t lo = from;  // every time before lo is before t
    std::size_t hi = from;  // the probe
    for (std::size_t step = 1; hi < times.size() and times[hi] < t; step *= 2) {
      lo = hi + 1;
      hi = std::min(hi + step, times.size());
    }
    const auto bracket = times.subspan(lo, hi - lo);
    return lo + static_cast<std::size_t>(std::ranges::lower_bound(bracket, t) -
                                         bracket.begin());
  }

  /// floor(a / q) for q >= 1. A q beyond int64 is larger than |a| for
  /// every a but int64_min (which it divides to exactly -1 at q = 2^63).
  [[nodiscard]] static constexpr std::int64_t floor_div(
      std::int64_t a, std::uint64_t q) noexcept {
    if (q > static_cast<std::uint64_t>(int64_max)) {
      return a < 0 ? -1 : 0;
    }
    const auto d = static_cast<std::int64_t>(q);
    return (a / d) - (a % d != 0 and a < 0 ? 1 : 0);
  }

  /// ceil(a / q) for q >= 1.
  [[nodiscard]] static constexpr std::int64_t ceil_div(
      std::int64_t a, std::uint64_t q) noexcept {
    if (q > static_cast<std::uint64_t>(int64_max)) {
      return a > 0 ? 1 : 0;
    }
    const auto d = static_cast<std::int64_t>(q);
    return (a / d) + (a % d != 0 and a > 0 ? 1 : 0);
  }

  /// k q in milliseconds, saturated at int64's limits.
  [[nodiscard]] static constexpr std::int64_t saturated_product(
      std::int64_t k, std::uint64_t q) noexcept {
    if (k == 0) {
      return 0;
    }
    if (q > static_cast<std::uint64_t>(int64_max)) {
      return k > 0 ? int64_max : int64_min;
    }
    const auto d = static_cast<std::int64_t>(q);
    // int64_min / d truncates toward zero, so it is ceil(int64_min / d):
    // the least k whose product does not fall below int64_min.
    if (k > 0) {
      return k > int64_max / d ? int64_max : k * d;
    }
    return k < int64_min / d ? int64_min : k * d;
  }

  std::uint64_t q_;     // milliseconds per column, >= 1
  std::int64_t first_;  // k of column 0
  std::size_t size_;    // columns, >= 1
};

}  // namespace mov::view
