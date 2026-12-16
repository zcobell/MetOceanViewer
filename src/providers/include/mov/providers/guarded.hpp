// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// A pool task that never lets an exception out (fetch::guarded,
// mov/fetch/thrown.hpp); the same on a SerialQueue is in serial_queue.hpp.

#include <QFuture>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>
#include <type_traits>
#include <utility>

#include "mov/fetch/thrown.hpp"

namespace mov::providers {

using fetch::Thrown;

/// Runs `task` on `pool` through fetch::guarded(). The future always
/// finishes with a value (the task's, or on_throw's); consume it with
/// then(context, f) and take_finished(). It is a pool head: never cancel
/// it or a chain on it (docs/gui-design.md §3.4, rule 2), and do not keep
/// it as a chain (chain.hpp).
template <class Task, class OnThrow>
  requires std::is_nothrow_invocable_r_v<std::invoke_result_t<Task&>, OnThrow&,
                                         Thrown>
[[nodiscard]] QFuture<std::invoke_result_t<Task&>> run_guarded(
    QThreadPool& pool, Task task, OnThrow on_throw) {
  return QtConcurrent::run(&pool,
                           [task = std::move(task),
                            on_throw = std::move(on_throw)]() mutable noexcept {
                             return fetch::guarded(task, on_throw);
                           });
}

}  // namespace mov::providers
