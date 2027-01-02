// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// A bounded wait on a future (docs/gui-design.md §4.12): its answer, or
// "timed out" when a bound passes first, while the answer itself is still
// delivered when it comes. The startup's USGS key read uses it
// (load_usgs_key), and so can any caller of SecretStore that must not wait
// for a keychain without end.

#include <QFuture>
#include <QFutureWatcher>
#include <QObject>
#include <QPromise>
#include <QThread>
#include <QtCore/QtGlobal>
#include <chrono>
#include <memory>
#include <optional>
#include <utility>
#include <variant>

#include "mov/app/timer.hpp"
#include "mov/providers/take_finished.hpp"

namespace mov::app {

/// The bound passed before the answer came.
struct TimedOut {
  friend bool operator==(TimedOut, TimedOut) = default;
};

/// The answer, or TimedOut.
template <class T>
using Within = std::variant<T, TimedOut>;

/// The two futures of a bounded wait. Both finish on the context's thread.
template <class T>
struct Bounded {
  /// The answer, or TimedOut when the bound passes first. Finishes once.
  QFuture<Within<T>> within_bound;
  /// The answer whenever it comes, after the bound too. In time, it
  /// finishes just before `within_bound`, so its Launch::Sync
  /// continuations run first.
  QFuture<T> answer;
};

namespace detail {

// One wait, a child of the caller's context: destroying the context
// destroys it, its timer and its promises (whose futures then finish
// cancelled), and drops the work's continuations, whose context it is.
// Plan §7's "no new" allows a QObject made with its parent.
template <class T>
class BoundedWait final : public QObject {
 public:
  BoundedWait(TimerSource& timers, QObject& context)
      : QObject{&context}, timer_{timers.make_timer([this] { time_out(); })} {
    within_.start();
    answer_.start();
  }
  BoundedWait(const BoundedWait&) = delete;
  BoundedWait& operator=(const BoundedWait&) = delete;
  BoundedWait(BoundedWait&&) = delete;
  BoundedWait& operator=(BoundedWait&&) = delete;
  ~BoundedWait() override = default;

  [[nodiscard]] Bounded<T> futures() {
    return Bounded<T>{.within_bound = within_.future(),
                      .answer = answer_.future()};
  }
  void arm(std::chrono::milliseconds bound) { timer_->start(bound); }

  // Watches `work` through a child QFutureWatcher, connected with this as
  // context: destroyed with this, it reports nothing after (a continuation
  // with this as context would: Qt cancels it, and its onCanceled runs,
  // while this is being destroyed).
  void watch(const QFuture<T>& work) {
    // Its parent, this, deletes it.
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
    auto* watcher = new QFutureWatcher<T>{this};
    QObject::connect(watcher, &QFutureWatcherBase::finished, this,
                     [this, watcher] {
                       QFuture<T> done = watcher->future();
                       if (done.isCanceled() or done.resultCount() == 0) {
                         cancelled();
                         return;
                       }
                       answered(providers::take_finished(done));
                     });
    watcher->setFuture(work);
  }

 private:
  // `answer` first: its continuations run before those of `within_bound`.
  void answered(T value) {
    timer_->stop();
    std::optional<Within<T>> in_time;
    if (not within_settled_) {
      within_settled_ = true;
      in_time.emplace(std::in_place_index<0>, value);
    }
    answer_.addResult(std::move(value));
    answer_.finish();
    if (in_time) {
      within_.addResult(*std::move(in_time));
      within_.finish();
    }
    deleteLater();
  }

  // The work finished cancelled: both futures finish cancelled now, not at
  // the bound.
  void cancelled() {
    timer_->stop();
    if (not within_settled_) {
      within_settled_ = true;
      within_.future().cancel();
      within_.finish();
    }
    answer_.future().cancel();
    answer_.finish();
    deleteLater();
  }

  void time_out() {
    if (within_settled_) {
      return;
    }
    within_settled_ = true;
    within_.addResult(Within<T>{TimedOut{}});
    within_.finish();
  }

  QPromise<Within<T>> within_;
  QPromise<T> answer_;
  std::unique_ptr<Timer> timer_;
  bool within_settled_ = false;
};

}  // namespace detail

/// Waits for `work` at most `bound`, on `context`'s thread, which must be
/// the calling thread (qFatal otherwise): a timer of `timers` gives the
/// bound. `within_bound` finishes with the answer or, when the bound passes
/// first, TimedOut; `answer` finishes with the answer whenever it comes. If
/// `work` finishes cancelled, both finish cancelled at once; if `context` is
/// destroyed first, both finish cancelled then. Consume them with
/// then(context, f).
template <class T>
[[nodiscard]] Bounded<T> bounded(const QFuture<T>& work, TimerSource& timers,
                                 QObject& context,
                                 std::chrono::milliseconds bound) {
  if (context.thread() != QThread::currentThread()) {
    qFatal("bounded: the context lives on another thread");
  }
  // It deletes itself once the work finishes, or its parent, `context`, does if
  // that goes first.
  // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
  auto* wait = new detail::BoundedWait<T>{timers, context};
  Bounded<T> futures = wait->futures();
  wait->arm(bound);
  wait->watch(work);
  return futures;
}

}  // namespace mov::app
