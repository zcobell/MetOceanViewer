// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Equal time axes, found. Private to mov::io.

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <numeric>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

#include "mov/core/time.hpp"

namespace mov::io::detail {

/// The different ones among the axes it is given, by their times, numbered as
/// they come. It keeps views: the axes must outlive it.
class AxisPool {
 public:
  struct Added {
    std::size_t index;
    bool is_new;
  };
  /// The number of `axis`. O(n) in its times.
  Added add(std::span<const core::Time> axis) {
    const auto [at, is_new] = numbers_.try_emplace(axis, axes_.size());
    if (is_new) {
      axes_.push_back(axis);
    }
    return Added{.index = at->second, .is_new = is_new};
  }

  [[nodiscard]] std::span<const std::span<const core::Time>> axes()
      const& noexcept {
    return axes_;
  }
  [[nodiscard]] std::span<const std::span<const core::Time>> axes() const&& =
      delete;

 private:
  struct Hash {
    std::size_t operator()(std::span<const core::Time> axis) const noexcept {
      // FNV-1a's, a time at once.
      constexpr std::uint64_t basis = 14695981039346656037ULL;
      constexpr std::uint64_t prime = 1099511628211ULL;
      return std::accumulate(
          axis.begin(), axis.end(), basis, [](std::uint64_t h, core::Time t) {
            const std::uint64_t mixed =
                (h ^ static_cast<std::uint64_t>(t.time_since_epoch().count())) *
                prime;
            return mixed ^ (mixed >> 32U);
          });
    }
  };
  struct Equal {
    bool operator()(std::span<const core::Time> a,
                    std::span<const core::Time> b) const noexcept {
      return (a.data() == b.data() and a.size() == b.size()) or
             std::ranges::equal(a, b);
    }
  };

  std::unordered_map<std::span<const core::Time>, std::size_t, Hash, Equal>
      numbers_;
  std::vector<std::span<const core::Time>> axes_;
};

}  // namespace mov::io::detail
