// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// How far a fetch is and whether it is alive (docs/providers-design.md §6.4):
// what the provider layer's job tells while the machine's steps run.

#include <algorithm>
#include <cstdint>

#include "mov/fetch/steps.hpp"

namespace mov::fetch {

/// What a fetch waits for now, the least hopeful first. A fetch has several
/// exchanges, waits and parses at once: together they are the most hopeful
/// of them (`combine`, with `none` for a fetch that has nothing to do).
enum class Activity : std::uint8_t {
  none,
  /// A pause the server asked for (Retry-After), of this fetch or of the
  /// host it waits for: until it is over nobody hears from the host.
  held,
  /// Its exchanges wait at the request gate, for a place or their turn.
  waiting,
  /// An answer is awaited, read, parsed or merged, or a retry backs off.
  active,
};

[[nodiscard]] constexpr Activity combine(Activity a, Activity b) noexcept {
  return std::max(a, b);
}

/// A fetch's progress, as a watchdog and a reader need it.
struct Progress {
  Units units{};
  Activity activity = Activity::none;
  /// Signs of life so far, only ever more: one for a unit done, an answer
  /// (whatever its status) and the bytes of a body, at most one a second for
  /// those; and, while an exchange of the fetch waits at the gate, one for each
  /// answer and each full 64 KiB of a body of its host to any fetch. A timeout
  /// is no sign, nor is being let through.
  std::uint64_t signs = 0;
  friend constexpr bool operator==(Progress, Progress) = default;
};

}  // namespace mov::fetch
