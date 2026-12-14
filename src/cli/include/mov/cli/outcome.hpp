// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The outcome of a run and its exit code (docs/providers-design.md section
// 9.3). Each unit of work (a station of a fetch, the one file of a convert)
// ends in a StationOutcome; the run's outcome is their join, and the exit
// code a total function of it.

#pragma once

#include <algorithm>
#include <cstdint>
#include <ranges>
#include <span>
#include <utility>

namespace mov::cli {

/// How one unit of work ended.
enum class StationOutcome : std::uint8_t {
  ok,
  /// Some of its data failed and was left out (`--partial` only).
  ok_partial,
  /// It succeeded and there was nothing to write.
  no_data,
  failed,
};

/// How the run ended, lowest precedence first. The join of two outcomes is
/// the later of them in this order, so the run's outcome is the first that
/// applies of: a usage error, an interruption, a failure, a partial result,
/// data, no data at all; `nothing` (no unit ran) is the identity. Mixed data
/// and no data is `ok`.
enum class RunOutcome : std::uint8_t {
  nothing,
  no_data,
  ok,
  ok_partial,
  failed,
  interrupted,
  usage,
};

[[nodiscard]] constexpr RunOutcome run_outcome(StationOutcome s) noexcept {
  switch (s) {
    case StationOutcome::ok:
      return RunOutcome::ok;
    case StationOutcome::ok_partial:
      return RunOutcome::ok_partial;
    case StationOutcome::no_data:
      return RunOutcome::no_data;
    case StationOutcome::failed:
      return RunOutcome::failed;
  }
  std::unreachable();  // the switch is total
}

/// The join: associative, commutative, idempotent, with `nothing` as the
/// identity (a bounded join-semilattice on a chain).
[[nodiscard]] constexpr RunOutcome join(RunOutcome a, RunOutcome b) noexcept {
  return a < b ? b : a;
}

/// The join of every unit's outcome; `nothing` when there are none.
[[nodiscard]] constexpr RunOutcome join(
    std::span<const StationOutcome> units) noexcept {
  return std::ranges::fold_left(
      units | std::views::transform(
                  [](StationOutcome s) { return run_outcome(s); }),
      RunOutcome::nothing,
      [](RunOutcome a, RunOutcome b) { return join(a, b); });
}

/// The process exit code: 0 success, 1 failure, 2 usage, 3 no data (a run
/// with no unit, too), 4 partial, 130 interrupted.
[[nodiscard]] constexpr int exit_code(RunOutcome outcome) noexcept {
  switch (outcome) {
    case RunOutcome::ok:
      return 0;
    case RunOutcome::failed:
      return 1;
    case RunOutcome::usage:
      return 2;
    case RunOutcome::nothing:
    case RunOutcome::no_data:
      return 3;
    case RunOutcome::ok_partial:
      return 4;
    case RunOutcome::interrupted:
      return 130;
  }
  std::unreachable();  // the switch is total
}

/// Whether the run's output is committed: data was produced and nothing
/// failed (strict output: any failure, or an interruption, leaves the target
/// untouched and standard output empty).
[[nodiscard]] constexpr bool commits_output(RunOutcome outcome) noexcept {
  switch (outcome) {
    case RunOutcome::ok:
    case RunOutcome::ok_partial:
      return true;
    case RunOutcome::nothing:
    case RunOutcome::no_data:
    case RunOutcome::failed:
    case RunOutcome::interrupted:
    case RunOutcome::usage:
      return false;
  }
  std::unreachable();  // the switch is total
}

}  // namespace mov::cli
