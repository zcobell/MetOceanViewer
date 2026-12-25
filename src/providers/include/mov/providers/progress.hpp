// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// A fetch's progress, read-only (docs/providers-design.md §6.4,
// docs/gui-design.md §4.3): Head<T>::progress() gives a ProgressView, and
// ProgressView::watch() delivers each change to a callback. Neither can
// cancel the fetch or take its result: KeptChain stays the only way to stop
// a fetch, and keep() the only way to read it.
//
// The progress is fetch::Progress: the units done of units known (decision
// 82: "3 of 5 requests"), as the job's machine reports them, what the fetch
// waits for, and its signs of life. It is not the QFuture's progress: Qt
// drops a progress value that follows the previous one within 40 ms
// (QFutureInterface's 25-per-second limit), and a QFutureWatcher could cancel.

#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QThread>
#include <QtGlobal>
#include <functional>
#include <memory>
#include <new>
#include <optional>
#include <utility>
#include <vector>

#include "mov/fetch/progress.hpp"

namespace mov::providers {

class ProgressView;

namespace detail {

/// A watch's callback and the context it runs on.
struct ProgressWatcher {
  QPointer<QObject> context;
  std::function<void(fetch::Progress)> on_change;
};

}  // namespace detail

/// Delivers a fetch's progress until it is destroyed or assigned over
/// (ProgressView::watch). Move-only; a default ProgressWatch delivers
/// nothing. It records the thread that made it, the head's: destroying or
/// assigning over an active watch elsewhere ends the process (qFatal).
class ProgressWatch {
 public:
  ProgressWatch() noexcept = default;
  ProgressWatch(const ProgressWatch&) = delete;
  ProgressWatch& operator=(const ProgressWatch&) = delete;
  ProgressWatch(ProgressWatch&& other) noexcept
      : watcher_{std::move(other.watcher_)}, thread_{other.thread_} {}
  ProgressWatch& operator=(ProgressWatch&& other) noexcept {
    if (this != &other) {
      release();
      watcher_ = std::move(other.watcher_);
      thread_ = other.thread_;
    }
    return *this;
  }
  ~ProgressWatch() { release(); }

  /// Whether it can still deliver: made by watch() on a view with a
  /// feed (a job's head), and neither moved from nor assigned over.
  [[nodiscard]] bool active() const noexcept { return watcher_ != nullptr; }

 private:
  friend class ProgressView;
  ProgressWatch(std::shared_ptr<detail::ProgressWatcher> watcher,
                const QThread* thread) noexcept
      : watcher_{std::move(watcher)}, thread_{thread} {}

  void release() noexcept {
    if (watcher_ and QThread::currentThread() != thread_) {
      qFatal("ProgressWatch: released on another thread than its watch()'s");
    }
    watcher_.reset();
  }

  /// The feed holds it weakly: destroying the watch ends the deliveries,
  /// queued ones included.
  std::shared_ptr<detail::ProgressWatcher> watcher_;
  const QThread* thread_{nullptr};
};

namespace detail {

/// A job's progress and who watches it, on the job's thread (the
/// Network's) only: the job publishes there, watch() subscribes there, and
/// each delivery runs there. The job and every view share it; only the job
/// publishes.
class ProgressFeed {
 public:
  /// Records `progress` and queues it to every live watcher, unless it
  /// equals the progress recorded last. Progress is advisory: a delivery
  /// that cannot allocate (Qt's queued call) is dropped, and latest() and
  /// the next change still tell.
  void publish(fetch::Progress progress) noexcept {
    if (latest_ == progress) {
      return;
    }
    latest_ = progress;
    std::erase_if(watchers_,
                  [](const std::weak_ptr<Watcher>& w) { return w.expired(); });
    for (const std::weak_ptr<Watcher>& watcher : watchers_) {
      try {
        deliver(watcher, progress);
      } catch (const std::bad_alloc&) {  // NOLINT(bugprone-empty-catch)
        // Dropped, as the comment above says.
      }
    }
  }

  /// The progress published last.
  [[nodiscard]] std::optional<fetch::Progress> latest() const noexcept {
    return latest_;
  }

 private:
  friend class mov::providers::ProgressView;
  using Watcher = ProgressWatcher;

  /// Queues `progress` on the watcher's context: a call that Qt drops when
  /// the context is destroyed first, and that does nothing when the watch
  /// is gone by the time it runs.
  static void deliver(const std::weak_ptr<Watcher>& watcher,
                      fetch::Progress progress) {
    const std::shared_ptr<Watcher> live = watcher.lock();
    if (not live or live->context.isNull()) {
      return;
    }
    QMetaObject::invokeMethod(
        live->context.data(),
        [watcher, progress] {
          // The watch may be destroyed inside the callback: `current`
          // keeps the callback alive until it returns.
          if (const std::shared_ptr<Watcher> current = watcher.lock()) {
            current->on_change(progress);
          }
        },
        Qt::QueuedConnection);
  }

  std::optional<fetch::Progress> latest_;
  std::vector<std::weak_ptr<Watcher>> watchers_;
};

}  // namespace detail

/// A fetch's progress, read-only: Head<T>::progress() makes one before
/// keep() consumes the head, and it outlives the head. Copyable and cheap. It
/// cannot cancel the fetch or reach its result. A head with no progress of its
/// own (a cache hit, finished at once) gives a view that reports nothing.
///
/// On the head's thread only, the Network's: there the job reports, and
/// there each change is delivered. latest() and watch() elsewhere end the
/// process (qFatal).
class ProgressView {
 public:
  /// Reports nothing.
  ProgressView() noexcept = default;

  /// The progress the fetch reported last; nullopt before its first report,
  /// and always for a view that reports nothing.
  [[nodiscard]] std::optional<fetch::Progress> latest() const {
    check_thread("ProgressView::latest: on another thread than the head's");
    return feed_ ? feed_->latest_ : std::nullopt;
  }

  /// Calls `on_change` with the latest progress, if the fetch has reported
  /// one (a fetch reports {0, n} as it starts, before a consumer can
  /// watch), then with each later change, in order, until the returned
  /// watch is destroyed or `context` is. On a view that reports nothing the
  /// watch is inactive.
  ///
  /// Each call is queued on `context`, never made from inside the fetch:
  /// the callback may cancel the fetch (through its KeptChain), start
  /// another or destroy the watch. Because calls are queued, a change can
  /// arrive after the kept stage, the last {n, n} included. A job finishes
  /// in the turn that reports its last change always when the last unit
  /// ends a fetch that fails (a 404 everywhere, say), and when its merge
  /// finishes before the continuation is attached; the stage then runs
  /// before the change's queued call. A change queued before
  /// KeptChain::cancel() also arrives after it. An owner that must hear the
  /// last change before the result, and nothing after the result or the
  /// cancel, uses keep(head, context, f, on_progress) (chain.hpp), whose
  /// last call may be synchronous.
  ///
  /// The caller and `context` are on the head's thread (anything else ends
  /// the process: qFatal), as for keep(); the watch is released there too.
  [[nodiscard]] ProgressWatch watch(
      QObject& context, std::function<void(fetch::Progress)> on_change) const {
    check_thread(
        "ProgressView::watch: the head, the context and the caller share "
        "one thread");
    if (context.thread() != QThread::currentThread()) {
      qFatal(
          "ProgressView::watch: the head, the context and the caller share "
          "one thread");
    }
    if (not feed_) {
      return {};
    }
    auto watcher =
        std::make_shared<detail::ProgressWatcher>(detail::ProgressWatcher{
            .context = &context, .on_change = std::move(on_change)});
    feed_->watchers_.push_back(watcher);
    if (feed_->latest_) {
      detail::ProgressFeed::deliver(watcher, *feed_->latest_);
    }
    return ProgressWatch{std::move(watcher), QThread::currentThread()};
  }

 private:
  template <class T>
  friend class Head;
  ProgressView(std::shared_ptr<detail::ProgressFeed> feed,
               const QThread* thread) noexcept
      : feed_{std::move(feed)}, thread_{thread} {}

  /// A view that reports nothing (no head) may be read anywhere.
  void check_thread(const char* message) const {
    if (thread_ != nullptr and thread_ != QThread::currentThread()) {
      qFatal("%s", message);
    }
  }

  std::shared_ptr<detail::ProgressFeed> feed_;
  const QThread* thread_{nullptr};
};

}  // namespace mov::providers
