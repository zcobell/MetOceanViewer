// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>

#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/providers/catalog.hpp"

/// How a station-list refresh ends (docs/gui-design.md §4.5): what
/// CatalogRefresher records, logs and, for a requested one, tells in a
/// toast (refresh_toasts.hpp).
namespace mov::app {

/// How long a refresh may go without a sign of life (StallClock).
inline constexpr std::chrono::seconds refresh_stall_timeout{120};
/// How long a refresh may go without one more of its requests done. It runs on
/// through the pauses a server asks for and the turns at a busy host, where
/// StallClock stands still or starts again: without it a network whose server
/// always asks for one more pause would keep its refresh, and the "refresh is
/// stopping" of the next, for the whole session.
inline constexpr std::chrono::minutes refresh_progress_timeout{15};

/// The refreshed catalog replaced the one in use (its layer is installed).
struct RefreshAccepted {
  std::size_t stations;
  /// The stations of the catalog it replaced.
  std::size_t previous;
  /// Writing it to the cache failed: it is used this session only.
  std::optional<io::Error> write_error;
};
/// The catalog in use stays: why (providers::RefreshProblem).
struct RefreshKept {
  providers::RefreshProblem problem;
};
/// The user cancelled it before its build finished.
struct RefreshCancelled {};
/// Which time limit a refresh ran into.
enum class StallRule : std::uint8_t {
  silent,      // no sign of life for refresh_stall_timeout
  no_progress  // no request done for refresh_progress_timeout
};
/// It ran into a time limit, so it was stopped.
struct RefreshStalled {
  StallRule rule;
};
/// The refreshed catalog was accepted (and written to the cache), but its
/// layer could not be built: the old layer stays this session.
struct RefreshLayerFailed {
  fetch::Thrown thrown;
};
/// How a refresh ended.
using RefreshOutcome =
    std::variant<RefreshAccepted, RefreshKept, RefreshCancelled, RefreshStalled,
                 RefreshLayerFailed>;

/// Who asked for a refresh: the startup, because the catalog is stale
/// (silent), or the user, under Settings › Data sources (its progress shown,
/// its end told in a toast).
enum class RefreshTrigger : std::uint8_t { background, requested };

}  // namespace mov::app
