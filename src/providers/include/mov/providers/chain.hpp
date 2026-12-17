// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// How an owner holds and stops a fetch (docs/providers-design.md §6.4,
// docs/gui-design.md §3.4 rule 2), as types:
//
// - Head<T>: a future that finishes on the Network's thread (a provider
//   fetch, a cache hit, a catalog build). Only the providers make one.
// - keep(head, context, f): the one way to consume a Head. It attaches f
//   with `context` on the same thread and returns the KeptChain.
// - KeptChain::cancel(): stops the fetch unless the chain has finished.
// - Head<T>::progress(): the fetch's progress, read-only (progress.hpp).
// - keep(head, context, f, on_progress): keep() with the progress watched
//   until the result or the cancel, and never after either; the last
//   change always reaches on_progress before f.
//
// A future of a pool task (run_guarded, CatalogStore::load, a
// SerialQueue's Posted) is not a Head, so it cannot be kept, and a chain
// that crosses a pool stage is never cancelled.

#include <QFuture>
#include <QObject>
#include <QThread>
#include <QtGlobal>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

#include "mov/providers/progress.hpp"

namespace mov::providers {

template <class T>
class Head;
class KeptChain;

namespace detail {
/// Makes and opens Heads and KeptChains: the providers' and their tests'.
struct HeadAccess;
}  // namespace detail

/// A future that finishes on `thread`, the Network's (a job's promise, a
/// cache hit's, CatalogBuilder::fetch's). Move-only; consume it with
/// keep(). Dropping it lets the fetch run to its end unobserved.
template <class T>
class Head {
 public:
  Head(const Head&) = delete;
  Head& operator=(const Head&) = delete;
  Head(Head&&) noexcept = default;
  Head& operator=(Head&&) noexcept = default;
  ~Head() = default;

  /// The fetch's progress, read-only: take it before keep() consumes the
  /// head, and watch it there (ProgressView::watch). A job's head reports
  /// its units; any other head (a cache hit) reports nothing.
  [[nodiscard]] ProgressView progress() const {
    return ProgressView{progress_, thread_};
  }

 private:
  friend struct detail::HeadAccess;
  Head(QFuture<T> future, const QThread* thread,
       std::shared_ptr<detail::ProgressFeed> progress) noexcept
      : future_{std::move(future)},
        thread_{thread},
        progress_{std::move(progress)} {}

  QFuture<T> future_;
  const QThread* thread_;
  std::shared_ptr<detail::ProgressFeed> progress_;
};

/// The future of a stage kept on a Head, and the way to stop it.
///
/// Precondition, checked by keep(): every link of the chain finishes on the
/// thread that kept it. The head finishes on the Network's thread, the
/// stage on its context's, and both are the calling thread. So the chain
/// is unfinished exactly while its head is, a cancel stops at a live head,
/// and the stage of a head that had already finished ran inside keep().
///
/// Move-only. A default KeptChain holds nothing; so does one that was
/// cancelled or moved from. Neither destroying nor assigning over a
/// KeptChain cancels it: the owner calls cancel().
class KeptChain {
 public:
  KeptChain() noexcept = default;
  KeptChain(const KeptChain&) = delete;
  KeptChain& operator=(const KeptChain&) = delete;
  KeptChain(KeptChain&& other) noexcept
      : chain_{std::exchange(other.chain_, std::nullopt)},
        thread_{other.thread_},
        watch_{std::move(other.watch_)} {}
  KeptChain& operator=(KeptChain&& other) noexcept {
    chain_ = std::exchange(other.chain_, std::nullopt);
    thread_ = other.thread_;
    watch_ = std::move(other.watch_);
    return *this;
  }
  ~KeptChain() = default;

  /// Cancels the chain unless it has finished, which reaches the head and
  /// the job behind it, and lets it go. On the thread that kept it (another
  /// ends the process: qFatal).
  ///
  /// A finished chain is never cancelled. Under Qt 6.11.3 a stage attached
  /// to a head that had already finished keeps a pointer to the head
  /// (QFutureInterfaceBasePrivate::nonConcludedParent) after the head is
  /// freed, and cancelChain() then locks a mutex in freed memory and hangs
  /// (QTBUG-151272, fixed for Qt 6.12; §6.4). Such a stage ran inside
  /// keep(), so its chain is finished, and the stale pointer is never
  /// walked.
  ///
  /// "Unfinished" is isFinished() alone: QFuture::isValid() is false for a
  /// continuation that has not started, the very chain to cancel.
  ///
  /// A chain kept with a progress callback also stops its progress: no
  /// change is delivered after cancel(), queued ones included.
  void cancel() {
    if (not chain_) {
      return;
    }
    if (QThread::currentThread() != thread_) {
      qFatal("KeptChain::cancel: on another thread than keep()'s");
    }
    if (watch_) {
      *watch_ = ProgressWatch{};
      watch_.reset();
    }
    if (not chain_->isFinished()) {
      chain_->cancelChain();
    }
    chain_.reset();
  }

 private:
  friend struct detail::HeadAccess;
  KeptChain(QFuture<void> chain, const QThread* thread) noexcept
      : chain_{std::move(chain)}, thread_{thread} {}

  std::optional<QFuture<void>> chain_;
  const QThread* thread_{nullptr};
  /// The progress watch of keep(head, context, f, on_progress), shared with
  /// the stage, which releases it before calling f; null otherwise.
  std::shared_ptr<ProgressWatch> watch_;
};

namespace detail {

struct HeadAccess {
  /// A head finishing on `thread`, with the job's progress, or none.
  template <class T>
  [[nodiscard]] static Head<T> make(
      QFuture<T> future, const QThread* thread,
      std::shared_ptr<detail::ProgressFeed> progress = nullptr) noexcept {
    return Head<T>{std::move(future), thread, std::move(progress)};
  }
  template <class T>
  [[nodiscard]] static QFuture<T> future(Head<T>&& head) noexcept {
    return std::move(head.future_);
  }
  template <class T>
  [[nodiscard]] static const QThread* thread(const Head<T>& head) noexcept {
    return head.thread_;
  }
  /// `chain` holding `watch` too, so that cancel() releases it.
  [[nodiscard]] static KeptChain with_watch(
      KeptChain chain, std::shared_ptr<ProgressWatch> watch) noexcept {
    chain.watch_ = std::move(watch);
    return chain;
  }
  [[nodiscard]] static KeptChain kept(QFuture<void> chain,
                                      const QThread* thread) noexcept {
    return KeptChain{std::move(chain), thread};
  }
};

}  // namespace detail

/// Attaches `f` to `head` with `context` (head.then(&context, f)) and keeps
/// the chain. `f` takes the head's future, finished and not cancelled, and
/// moves the value out with take_finished(); it does not run when the chain
/// was cancelled, or when `context` was destroyed first.
///
/// On the head's thread, with `context` on it too (anything else ends the
/// process: qFatal): that is KeptChain's precondition. When the head has
/// finished already, `f` runs inside keep().
template <class T, class F>
  requires std::is_void_v<std::invoke_result_t<F&, QFuture<T>>>
[[nodiscard]] KeptChain keep(Head<T> head, QObject& context, F f) {
  const QThread* here = QThread::currentThread();
  if (detail::HeadAccess::thread(head) != here or context.thread() != here) {
    qFatal("keep: the head, its context and the caller share one thread");
  }
  QFuture<void> chain =
      detail::HeadAccess::future(std::move(head)).then(&context, std::move(f));
  return detail::HeadAccess::kept(std::move(chain), here);
}

namespace detail {

/// The callback of keep(head, context, f, on_progress), and the last
/// progress it was given.
template <class P>
struct ProgressRelay {
  P on_progress;
  std::optional<fetch::Progress> heard;

  void tell(fetch::Progress progress) {
    heard = progress;
    on_progress(progress);
  }
};

}  // namespace detail

/// keep(), with the fetch's progress delivered to `on_progress` on
/// `context` (ProgressView::watch) until the stage runs or the chain is
/// cancelled, and never after.
///
/// - The stage releases the watch, then gives `on_progress` the fetch's
///   latest progress if that was not the last one it heard, then calls
///   `f`. So `on_progress` always hears the last change before `f`, even
///   when the job finished in the turn that reported it (the change's
///   queued call had not run yet); a change between two others may be
///   skipped that way, never the last.
/// - KeptChain::cancel() releases the watch too: no progress arrives after
///   the cancel, a change queued before it included.
/// - Destroying the KeptChain without cancel() leaves the watch to the
///   stage.
///
/// The thread rules are keep()'s and ProgressView::watch's.
template <class T, class F, class P>
  requires std::is_void_v<std::invoke_result_t<F&, QFuture<T>>> and
           std::is_invocable_v<P&, fetch::Progress>
[[nodiscard]] KeptChain keep(Head<T> head, QObject& context, F f,
                             P on_progress) {
  auto relay =
      std::make_shared<detail::ProgressRelay<P>>(detail::ProgressRelay<P>{
          .on_progress = std::move(on_progress), .heard = std::nullopt});
  const ProgressView view = head.progress();
  auto watch = std::make_shared<ProgressWatch>(view.watch(
      context, [relay](fetch::Progress progress) { relay->tell(progress); }));
  KeptChain chain =
      keep(std::move(head), context,
           [watch, view, relay, f = std::move(f)](QFuture<T> future) mutable {
             *watch = ProgressWatch{};  // drops the calls still queued
             if (const std::optional<fetch::Progress> last = view.latest();
                 last and last != relay->heard) {
               relay->tell(*last);
             }
             f(std::move(future));
           });
  return detail::HeadAccess::with_watch(std::move(chain), std::move(watch));
}

}  // namespace mov::providers
