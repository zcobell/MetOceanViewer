// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Work off the Network's thread never lets an exception out: one that
// escaped a pool thread would end the process, and one stored in a future
// would be rethrown by the continuation that takes the result
// (docs/providers-design.md §6.4). guarded() turns a throw into a value;
// run_guarded() starts a task through it (here on a thread pool; on a
// SerialQueue in serial_queue.hpp).

#include <QFuture>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>
#include <cstdint>
#include <new>
#include <type_traits>
#include <utility>

namespace mov::providers {

/// Why guarded() did not return the task's value.
enum class Thrown : std::uint8_t {
  out_of_memory,  ///< std::bad_alloc
  other,          ///< anything else: a bug
};

/// `task()`, or `on_throw(Thrown)` when it throws. `on_throw` returns the
/// task's type and must not throw itself (that ends the process).
template <class Task, class OnThrow>
  requires std::is_invocable_r_v<std::invoke_result_t<Task&>, OnThrow&, Thrown>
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

/// Runs `task` on `pool` through guarded(). The future always finishes with
/// a value (the task's, or on_throw's); consume it with then(context, f)
/// and take_finished().
template <class Task, class OnThrow>
  requires std::is_invocable_r_v<std::invoke_result_t<Task&>, OnThrow&, Thrown>
[[nodiscard]] QFuture<std::invoke_result_t<Task&>> run_guarded(
    QThreadPool& pool, Task task, OnThrow on_throw) {
  return QtConcurrent::run(&pool,
                           [task = std::move(task),
                            on_throw = std::move(on_throw)]() mutable noexcept {
                             return guarded(task, on_throw);
                           });
}

}  // namespace mov::providers
