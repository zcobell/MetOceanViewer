// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The run's outcome and exit code (docs/providers-design.md section 9.3):
// the join's laws and the exit table, at compile time.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <initializer_list>
#include <span>

#include "mov/cli/outcome.hpp"

namespace {

using mov::cli::commits_output;
using mov::cli::exit_code;
using mov::cli::join;
using mov::cli::RunOutcome;
using mov::cli::StationOutcome;

constexpr std::array all_outcomes{
    RunOutcome::nothing,    RunOutcome::no_data, RunOutcome::ok,
    RunOutcome::ok_partial, RunOutcome::failed,  RunOutcome::interrupted,
    RunOutcome::usage,
};

constexpr bool identity_holds() {
  return std::ranges::all_of(all_outcomes, [](RunOutcome a) {
    return join(RunOutcome::nothing, a) == a and
           join(a, RunOutcome::nothing) == a;
  });
}

constexpr bool idempotent_and_commutative() {
  for (const RunOutcome a : all_outcomes) {
    if (join(a, a) != a) {
      return false;
    }
    for (const RunOutcome b : all_outcomes) {
      if (join(a, b) != join(b, a)) {
        return false;
      }
    }
  }
  return true;
}

constexpr bool associative() {
  for (const RunOutcome a : all_outcomes) {
    for (const RunOutcome b : all_outcomes) {
      for (const RunOutcome c : all_outcomes) {
        if (join(join(a, b), c) != join(a, join(b, c))) {
          return false;
        }
      }
    }
  }
  return true;
}

constexpr int run_of(std::initializer_list<StationOutcome> units) {
  return exit_code(
      join(std::span<const StationOutcome>{units.begin(), units.size()}));
}

}  // namespace

TEST_CASE("RunOutcome's join is a bounded semilattice", "[cli][outcome]") {
  STATIC_REQUIRE(identity_holds());
  STATIC_REQUIRE(idempotent_and_commutative());
  STATIC_REQUIRE(associative());
}

TEST_CASE("exit_code: the table of section 9.3", "[cli][outcome]") {
  STATIC_REQUIRE(exit_code(RunOutcome::ok) == 0);
  STATIC_REQUIRE(exit_code(RunOutcome::failed) == 1);
  STATIC_REQUIRE(exit_code(RunOutcome::usage) == 2);
  STATIC_REQUIRE(exit_code(RunOutcome::no_data) == 3);
  STATIC_REQUIRE(exit_code(RunOutcome::nothing) == 3);
  STATIC_REQUIRE(exit_code(RunOutcome::ok_partial) == 4);
  STATIC_REQUIRE(exit_code(RunOutcome::interrupted) == 130);
}

TEST_CASE("the join of stations: first matching row wins", "[cli][outcome]") {
  using enum StationOutcome;
  // Mixed data and no data is success.
  STATIC_REQUIRE(run_of({ok, no_data, ok}) == 0);
  STATIC_REQUIRE(run_of({no_data, no_data}) == 3);
  // An empty selection has no data.
  STATIC_REQUIRE(run_of({}) == 3);
  STATIC_REQUIRE(run_of({ok, ok_partial, no_data}) == 4);
  // A failure outranks a partial result.
  STATIC_REQUIRE(run_of({ok_partial, failed, ok}) == 1);
  STATIC_REQUIRE(run_of({failed}) == 1);
  // 130 > 1 and usage first.
  STATIC_REQUIRE(exit_code(join(RunOutcome::failed, RunOutcome::interrupted)) ==
                 130);
  STATIC_REQUIRE(exit_code(join(RunOutcome::interrupted, RunOutcome::usage)) ==
                 2);
}

TEST_CASE("output is committed on data without failure only",
          "[cli][outcome]") {
  STATIC_REQUIRE(commits_output(RunOutcome::ok));
  STATIC_REQUIRE(commits_output(RunOutcome::ok_partial));
  STATIC_REQUIRE(not commits_output(RunOutcome::nothing));
  STATIC_REQUIRE(not commits_output(RunOutcome::no_data));
  STATIC_REQUIRE(not commits_output(RunOutcome::failed));
  STATIC_REQUIRE(not commits_output(RunOutcome::interrupted));
  STATIC_REQUIRE(not commits_output(RunOutcome::usage));
}

TEST_CASE("run_outcome maps each station outcome", "[cli][outcome]") {
  STATIC_REQUIRE(mov::cli::run_outcome(StationOutcome::ok) == RunOutcome::ok);
  STATIC_REQUIRE(mov::cli::run_outcome(StationOutcome::ok_partial) ==
                 RunOutcome::ok_partial);
  STATIC_REQUIRE(mov::cli::run_outcome(StationOutcome::no_data) ==
                 RunOutcome::no_data);
  STATIC_REQUIRE(mov::cli::run_outcome(StationOutcome::failed) ==
                 RunOutcome::failed);
}
