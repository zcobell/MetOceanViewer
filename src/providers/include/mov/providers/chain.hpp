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
//   change always reaches on_progress before f (told synchronously when
//   its queued call has not run yet).
//
// A future of a pool task (run_guarded, CatalogStore::load, a
// SerialQueue's Posted) is not a Head, so it cannot be kept, and a chain
// that crosses a pool stage is never cancelled.

#include <QFuture>
#include <QObject>
#include <QPointer>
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

/// The progress of keep(head, context, f, on_progress), shared by its
/// KeptChain and its stage: the watch, and whether the chain was
/// cancelled. cancel() releases the watch and sets `stopped`, so a stage
/// whose last progress call cancels the chain does not go on to call f.
struct KeptProgress {
  ProgressWatch watch;
  bool stopped = false;
};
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
/// is unfinished while its head is, a cancel stops at a live head, and the
/// stage of a head that had already finished ran inside keep(). The one
/// other unfinished moment is while the stage runs (a cancel from inside
/// it, as a progress callback of keep(head, context, f, on_progress) may
/// make): the head has finished and Qt unlinked the stage from it before
/// running it, so cancelChain() cancels the stage's own future and walks
/// to no head.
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
        progress_{std::move(other.progress_)} {}
  KeptChain& operator=(KeptChain&& other) noexcept {
    chain_ = std::exchange(other.chain_, std::nullopt);
    thread_ = other.thread_;
    progress_ = std::move(other.progress_);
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
  /// change is delivered after cancel(), queued ones included, and a
  /// stage that is running (its last progress call cancelled) does not
  /// call f.
  void cancel() {
    if (not chain_) {
      return;
    }
    if (QThread::currentThread() != thread_) {
      qFatal("KeptChain::cancel: on another thread than keep()'s");
    }
    if (progress_) {
      progress_->watch = ProgressWatch{};
      progress_->stopped = true;
      progress_.reset();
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
  /// The progress of keep(head, context, f, on_progress), shared with the
  /// stage; null otherwise.
  std::shared_ptr<detail::KeptProgress> progress_;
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
    return std::move(head).future_;
  }
  template <class T>
  [[nodiscard]] static const QThread* thread(const Head<T>& head) noexcept {
    return head.thread_;
  }
  /// `chain` holding `progress` too, so that cancel() stops it.
  [[nodiscard]] static KeptChain with_progress(
      KeptChain chain, std::shared_ptr<KeptProgress> progress) noexcept {
    chain.progress_ = std::move(progress);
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
/// progress it was given. Comparing values is enough to tell whether the
/// latest progress was heard: only its activity goes back and forth, so a
/// later change that equals the one heard has nothing new to tell.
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
/// `context` until the stage runs or the chain is cancelled, and never
/// after.
///
/// - Each change is a call queued on `context` (ProgressView::watch),
///   except the last one, in one case: when the stage runs before the
///   last change's queued call (a job finishes in the turn that reports
///   its last change), the stage releases the watch, which drops that
///   call, and tells the latest progress to `on_progress` itself, just
///   before `f`. When the head had finished already, that is inside
///   keep(). So `on_progress` always hears the last change before `f`; a
///   change between two others may be skipped that way, never the last.
/// - That synchronous call has `f`'s rules: it runs inside the head's
///   finish() (or keep()). It may cancel the chain or destroy `context`:
///   `f` is then not called.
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
  auto progress = std::make_shared<detail::KeptProgress>(detail::KeptProgress{
      .watch =
          view.watch(context, [relay](fetch::Progress p) { relay->tell(p); }),
      .stopped = false});
  KeptChain chain =
      keep(std::move(head), context,
           [progress, view, relay, guard = QPointer<QObject>{&context},
            // Moved into `f` below, which may take a const&.
            // NOLINTNEXTLINE(performance-unnecessary-value-param)
            f = std::move(f)](QFuture<T> future) mutable {
             progress->watch = ProgressWatch{};  // drops the calls still queued
             if (const std::optional<fetch::Progress> last = view.latest();
                 last and last != relay->heard) {
               relay->tell(*last);
               if (progress->stopped or guard.isNull()) {
                 return;  // cancelled, or the context destroyed, by the call
               }
             }
             f(std::move(future));
           });
  return detail::HeadAccess::with_progress(std::move(chain),
                                           std::move(progress));
}

}  // namespace mov::providers
