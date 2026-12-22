// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include "mov/core/series_ops.hpp"
#include "mov/core/to_vector.hpp"

/// The chart's drawing index (docs/chart-design.md section 5.1, K1): where
/// the smallest and the largest value of any index range are, over a
/// series' values packed into one array of doubles.
namespace mov::view {

/// The indices of a range's first smallest and first largest value.
struct Extrema {
  std::size_t min;
  std::size_t max;
  friend constexpr bool operator==(Extrema, Extrema) = default;
};

/// Finite values and a pyramid of their extremes. Level 0 holds one node per
/// whole block of block_size values, {min, max, imin, imax} in 24 bytes;
/// each level above joins neighbouring nodes in pairs (an odd last node has
/// no parent and is never needed). The levels add up to under two nodes per
/// block: about 3 bytes a value beside the values' 8.
///
/// A join keeps the smaller minimum and, between equal ones, the earlier
/// index; the same for the maximum. That is lexicographic on (value, index),
/// so it is associative and commutative and a query may join nodes in any
/// order: a query's answer is always the first occurrence, as
/// core::summarize's (std::ranges::min_element and max_element; never
/// minmax_element, which returns the last maximum).
///
/// A query scans the values left over at both ends with min_element and
/// max_element and joins at most two nodes per level: O(block_size +
/// log(n / block_size)). Fewer than linear_below values are scanned outright.
///
/// The values are finite (PlotSeries packs Sample values, finite by
/// construction). -0.0 and 0.0 are equal values, so the first of them is the
/// extreme, as in core::Bucket. A default index is empty.
class MinMaxIndex {
 public:
  static constexpr std::size_t block_size = 16;
  /// Ranges shorter than this are scanned without the pyramid.
  static constexpr std::size_t linear_below = 2 * block_size;
  /// The most values an index holds: node positions are 32-bit.
  static constexpr std::size_t max_size =
      std::numeric_limits<std::uint32_t>::max();

  constexpr MinMaxIndex() noexcept = default;

  /// The index of `values`, which it keeps. O(n). Throws std::length_error
  /// past max_size, as a vector does past its max_size.
  [[nodiscard]] static constexpr MinMaxIndex make(std::vector<double> values) {
    if (values.size() > max_size) {
      throw std::length_error{"MinMaxIndex: more than 2^32 - 1 values"};
    }
    MinMaxIndex index;
    index.values_ = std::move(values);
    index.build_levels();
    return index;
  }

  /// The values, in the order given.
  [[nodiscard]] constexpr std::span<const double> values() const& noexcept {
    return values_;
  }
  std::span<const double> values() const&& = delete;

  [[nodiscard]] constexpr std::size_t size() const noexcept {
    return values_.size();
  }
  [[nodiscard]] constexpr bool empty() const noexcept {
    return values_.empty();
  }

  /// Where the extremes of the values at [w.lo, w.hi) are; nullopt when that
  /// holds no value. Total: hi is cut to size(), and lo >= hi is empty.
  [[nodiscard]] constexpr std::optional<Extrema> query(
      core::Window w) const noexcept {
    const std::size_t lo = w.lo;
    const std::size_t hi = std::min(w.hi, values_.size());
    if (not(lo < hi)) {
      return std::nullopt;
    }
    if (hi - lo < linear_below) {
      return extrema_of(scanned(lo, hi));
    }
    // At least linear_below values, so at least one whole block: the whole
    // blocks [first, past) and fewer than block_size values at each end.
    const std::size_t first = (lo + block_size - 1) / block_size;
    const std::size_t past = hi / block_size;
    Node joint = from_blocks(first, past);
    if (lo < first * block_size) {
      joint = joined(joint, scanned(lo, first * block_size));
    }
    if (past * block_size < hi) {
      joint = joined(joint, scanned(past * block_size, hi));
    }
    return extrema_of(joint);
  }

  /// Equal when built from equal values (the nodes follow from them).
  friend constexpr bool operator==(const MinMaxIndex&,
                                   const MinMaxIndex&) = default;

 private:
  struct Node {
    double min;
    double max;
    std::uint32_t imin;
    std::uint32_t imax;
    friend constexpr bool operator==(const Node&, const Node&) = default;
  };
  static_assert(sizeof(Node) == 24);

  /// The extremes of a and b, lexicographic on (value, index).
  [[nodiscard]] static constexpr Node joined(const Node& a,
                                             const Node& b) noexcept {
    const bool a_min = a.min < b.min or (a.min == b.min and a.imin < b.imin);
    const bool a_max = a.max > b.max or (a.max == b.max and a.imax < b.imax);
    return Node{.min = a_min ? a.min : b.min,
                .max = a_max ? a.max : b.max,
                .imin = a_min ? a.imin : b.imin,
                .imax = a_max ? a.imax : b.imax};
  }

  [[nodiscard]] static constexpr Extrema extrema_of(const Node& n) noexcept {
    return Extrema{.min = n.imin, .max = n.imax};
  }

  /// The node of the values at [lo, hi), lo < hi <= size(): the first
  /// smallest and the first largest.
  [[nodiscard]] constexpr Node scanned(std::size_t lo,
                                       std::size_t hi) const noexcept {
    const auto part = std::span<const double>{values_}.subspan(lo, hi - lo);
    const auto smallest = std::ranges::min_element(part);
    const auto largest = std::ranges::max_element(part);
    return Node{.min = *smallest,
                .max = *largest,
                .imin = position(lo, smallest - part.begin()),
                .imax = position(lo, largest - part.begin())};
  }

  [[nodiscard]] static constexpr std::uint32_t position(
      std::size_t lo, std::ptrdiff_t offset) noexcept {
    // make refused more than max_size values, so this fits.
    return static_cast<std::uint32_t>(lo + static_cast<std::size_t>(offset));
  }

  /// The nodes of a level: 0 for the blocks, each one above half as many.
  [[nodiscard]] constexpr std::span<const Node> level(
      std::size_t height) const noexcept {
    return std::span<const Node>{nodes_}.subspan(
        starts_[height], starts_[height + 1] - starts_[height]);
  }

  /// The join of the whole blocks [first, past), first < past <= the blocks:
  /// bottom up, taking a node at an odd left end or right end of the range,
  /// then halving it. Each node taken covers whole blocks inside the range,
  /// and every level the range reaches exists, since a parent needs both of
  /// its children.
  [[nodiscard]] constexpr Node from_blocks(std::size_t first,
                                           std::size_t past) const noexcept {
    Node joint = level(0)[first];
    ++first;
    for (std::size_t height = 0; first < past; ++height) {
      const std::span<const Node> row = level(height);
      if (first % 2 == 1) {
        joint = joined(joint, row[first]);
        ++first;
      }
      if (past % 2 == 1) {
        --past;
        joint = joined(joint, row[past]);
      }
      first /= 2;
      past /= 2;
    }
    return joint;
  }

  /// Level 0 from the values, then each level from the one below until a
  /// level has fewer than two nodes. Fewer values than a block leave no
  /// level, as a default index has none.
  constexpr void build_levels() {
    const std::size_t blocks = values_.size() / block_size;
    if (blocks == 0) {
      return;
    }
    nodes_ =
        core::to_vector(std::views::iota(std::size_t{0}, blocks) |
                        std::views::transform([this](std::size_t b) {
                          return scanned(b * block_size, (b + 1) * block_size);
                        }));
    nodes_.reserve(2 * blocks);  // every level: blocks/2 + blocks/4 + ...
    starts_ = {0, blocks};
    for (std::size_t below = blocks; below >= 2; below /= 2) {
      const std::size_t start = starts_[starts_.size() - 2];
      for (std::size_t j = 0; j < below / 2; ++j) {
        const Node parent =
            joined(nodes_[start + (2 * j)], nodes_[start + (2 * j) + 1]);
        nodes_.push_back(parent);
      }
      starts_.push_back(nodes_.size());
    }
  }

  std::vector<double> values_;
  std::vector<Node> nodes_;          // level 0, then each level above
  std::vector<std::size_t> starts_;  // where each level starts, then the end
};

}  // namespace mov::view
