// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <cassert>
#include <optional>

#include "mov/core/time.hpp"

namespace mov::view {

/// The first and the last time of some samples, both included:
/// first <= last.
struct TimeSpan {
  core::Time first;
  core::Time last;
  friend constexpr bool operator==(const TimeSpan&, const TimeSpan&) = default;
};

/// The smallest span that holds both, each with first <= last; nullopt (no
/// sample) is the identity.
[[nodiscard]] constexpr std::optional<TimeSpan> join(
    const std::optional<TimeSpan>& a,
    const std::optional<TimeSpan>& b) noexcept {
  if (not a or not b) {
    return a ? a : b;
  }
  assert(a->first <= a->last and b->first <= b->last);
  return TimeSpan{.first = std::ranges::min(a->first, b->first),
                  .last = std::ranges::max(a->last, b->last)};
}

}  // namespace mov::view
