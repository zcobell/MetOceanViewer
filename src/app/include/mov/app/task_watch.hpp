// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Tasks that a view-model of the GUI thread starts and hears of
// (docs/gui-design.md §3.4).

#include <QFuture>
#include <QFutureWatcher>
#include <QObject>
#include <QThreadPool>
#include <atomic>
#include <expected>
#include <memory>
#include <type_traits>
#include <utility>
#include <variant>

#include "mov/app/read_error.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/providers/guarded.hpp"

namespace mov::app {

/// Calls `on_start` when the task of `future` starts and `on_end` with the
/// future when it ends, cancelled or not, both on `owner`'s thread and never
/// from here. A task that nobody wants any more is still heard of, so either
/// asks first whether it is. QFutureWatcher hears a pool future's end or cancel
/// without a continuation (§3.4 rule 3); it is `owner`'s until the task ends.
template <class T, class OnStart, class OnEnd>
void watch(QObject& owner, const QFuture<T>& future, OnStart on_start,
           OnEnd on_end) {
  // Its end deletes it, or its parent, `owner`, does if that goes first.
  // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
  auto* const watcher = new QFutureWatcher<T>{&owner};
  QObject::connect(watcher, &QFutureWatcherBase::started, &owner,
                   std::move(on_start));
  QObject::connect(watcher, &QFutureWatcherBase::finished, &owner,
                   [watcher, on_end = std::move(on_end)] {
                     watcher->deleteLater();
                     on_end(watcher->future());
                   });
  watcher->setFuture(future);
  // The analyzer does not see that a QObject is its parent's.
}  // NOLINT(clang-analyzer-cplusplus.NewDeleteLeaks)

/// `work` (io::ReadContext -> expected<V, io::Error>) on the global pool: its
/// error or throw as a ReadError. `stop` stops it, at its next poll.
template <class Work>
[[nodiscard]] auto start_on_global_pool(
    Work work, std::shared_ptr<const std::atomic<bool>> stop) {
  using V =
      typename std::invoke_result_t<Work&, const io::ReadContext&>::value_type;
  using Result = QueuedRead<V>;
  return providers::run_guarded(
      *QThreadPool::globalInstance(),
      [work = std::move(work), stop = std::move(stop)]() mutable -> Result {
        const io::ReadContext ctx{.limits = {}, .stop = core::StopToken{[stop] {
                                                  return stop->load();
                                                }}};
        return work(ctx).transform_error(
            [](io::Error error) { return ReadError{std::move(error)}; });
      },
      [](fetch::Thrown thrown) noexcept -> Result {
        return std::unexpected{ReadError{thrown}};
      });
}

/// Whether `error` is that the task was stopped.
[[nodiscard]] inline bool is_stopped(const ReadError& error) {
  const auto* const of_file = std::get_if<io::Error>(&error);
  return of_file != nullptr and std::holds_alternative<io::Cancelled>(*of_file);
}

}  // namespace mov::app
