// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Work off the calling thread never lets an exception out: one that
// escaped a pool thread would end the process, and one stored in a future
// would be rethrown by the continuation that takes the result
// (docs/providers-design.md §6.4). guarded() turns a throw into a value;
// the providers start their tasks through it (providers::run_guarded).

#include <cstdint>
#include <new>
#include <optional>
#include <type_traits>
#include <variant>

#include "mov/fetch/error.hpp"

namespace mov::fetch {

/// Why guarded() did not return the task's value.
enum class Thrown : std::uint8_t {
  out_of_memory,  ///< std::bad_alloc
  other,          ///< anything else: a bug
};

/// `task()`, or `on_throw(<what was thrown>)` when it throws. `on_throw`
/// returns the task's type without throwing (a throw from it would end the
/// process here): it hands back a value made before the task ran, or one
/// that needs no allocation, since the task may have run out of memory.
template <class Task, class OnThrow>
  requires std::is_nothrow_invocable_r_v<std::invoke_result_t<Task&>, OnThrow&,
                                         Thrown>
[[nodiscard]] std::invoke_result_t<Task&> guarded(Task& task,
                                                  OnThrow& on_throw) noexcept {
  try {
    return task();
  } catch (const std::bad_alloc&) {
    return on_throw(Thrown::out_of_memory);
  } catch (...) {
    return on_throw(Thrown::other);
  }
}

/// The fetch error of a task that threw: OutOfMemory or TaskFailed.
[[nodiscard]] inline Error error_of(Thrown thrown) noexcept {
  switch (thrown) {
    case Thrown::out_of_memory:
      return OutOfMemory{};
    case Thrown::other:
      return TaskFailed{};
  }
  return TaskFailed{};  // not an enumerator: treated as a bug
}

/// error_of's inverse: what was thrown when `error` says a task threw, else
/// nullopt (the error is the input's or the service's).
[[nodiscard]] inline std::optional<Thrown> thrown_of(
    const Error& error) noexcept {
  if (std::holds_alternative<OutOfMemory>(error)) {
    return Thrown::out_of_memory;
  }
  if (std::holds_alternative<TaskFailed>(error)) {
    return Thrown::other;
  }
  return std::nullopt;
}

}  // namespace mov::fetch
