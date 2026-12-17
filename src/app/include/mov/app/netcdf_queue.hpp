// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Every netCDF call of the app, one at a time on a thread of its own
// (docs/gui-design.md §3.4): netCDF-C is not thread-safe
// (mov/io/netcdf/file.hpp). File detection goes ahead of reads (Add data,
// §4.9). A SerialQueue that cancels what is left when it is destroyed.

#include <concepts>
#include <expected>
#include <filesystem>
#include <type_traits>
#include <utility>
#include <variant>

#include "mov/app/read_error.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/error.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/providers/serial_queue.hpp"

namespace mov::app {

namespace detail {

/// The value of a reader's io result.
template <class R>
struct ReaderValue;
template <class V>
struct ReaderValue<std::expected<V, io::Error>> {
  using type = V;
};

}  // namespace detail

/// A reader the queue runs: called once with the read's limits and stop
/// token, it returns its value or an io error.
template <class R>
concept QueuedReader = std::invocable<R&, const io::ReadContext&> and requires {
  typename detail::ReaderValue<
      std::invoke_result_t<R&, const io::ReadContext&>>::type;
};

/// The netCDF queue (AppServices owns the one). post-like calls return a
/// providers::Posted: consume its future with then(context, f), and stop one
/// task with its TaskStop (immediate for a task still queued, at the next
/// stop poll for the running one), never through a chain. Destroying the
/// queue cancels every task, the running one at its next poll, then waits
/// for it (the teardown order is AppServices', app_services.hpp). Any
/// thread may post.
class NetcdfQueue {
 public:
  NetcdfQueue();

  /// io::detect_file on the queue, ahead of every read not yet running.
  /// Detection reads at most a few attributes, so it polls no stop token.
  [[nodiscard]] providers::Posted<QueuedRead<io::FileDetection>> detect(
      std::filesystem::path file, io::ReadLimits limits = {});

  /// Runs `reader` on the queue after the detections and earlier reads,
  /// with `limits` and the task's stop token. A throw becomes
  /// fetch::Thrown; a reader stopped before or while it runs finishes the
  /// future cancelled.
  template <QueuedReader R>
  [[nodiscard]] auto read(R reader, io::ReadLimits limits = {}) {
    using V = typename detail::ReaderValue<
        std::invoke_result_t<R&, const io::ReadContext&>>::type;
    return post<V>(
        providers::SerialQueue::Priority::normal,
        [reader = std::move(reader), limits](core::StopToken stop) mutable {
          return reader(
              io::ReadContext{.limits = limits, .stop = std::move(stop)});
        });
  }

  /// Cancels every task, the running one at its next stop poll, without
  /// waiting: the first step of the teardown, so that the join that
  /// follows is short (app_services.hpp).
  void cancel_all() { queue_.cancel_all(); }

 private:
  /// Runs `task` (StopToken -> expected<V, io::Error>) on the queue with
  /// `priority`, its error or throw as a ReadError.
  template <class V, class Task>
  [[nodiscard]] providers::Posted<QueuedRead<V>> post(
      providers::SerialQueue::Priority priority, Task task) {
    return providers::run_guarded(
        queue_, priority,
        [task =
             std::move(task)](core::StopToken stop) mutable -> QueuedRead<V> {
          auto value = task(std::move(stop));
          if (not value) {
            return std::unexpected{ReadError{std::move(value).error()}};
          }
          return *std::move(value);
        },
        [](fetch::Thrown thrown) noexcept -> QueuedRead<V> {
          return std::unexpected{ReadError{thrown}};
        });
  }

  providers::SerialQueue queue_;
};

}  // namespace mov::app
