// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QMetaObject>
#include <QObject>
#include <functional>
#include <utility>

namespace mov::app {

/// A job that runs once for all that asked for it in one turn of the event
/// loop. A member of the QObject it is made with, whose thread runs it and with
/// which it ends.
class OncePerTurn {
 public:
  OncePerTurn(QObject& owner, std::function<void()> job)
      : owner_{owner}, job_{std::move(job)} {}
  OncePerTurn(const OncePerTurn&) = delete;
  OncePerTurn& operator=(const OncePerTurn&) = delete;
  OncePerTurn(OncePerTurn&&) = delete;
  OncePerTurn& operator=(OncePerTurn&&) = delete;
  ~OncePerTurn() = default;

  /// Runs the job on the next turn.
  void ask() {
    if (due_) {
      return;
    }
    due_ = true;
    QMetaObject::invokeMethod(
        &owner_,
        [this] {
          if (due_) {
            run();
          }
        },
        Qt::QueuedConnection);
  }
  /// Whoever has asked wants it no more.
  void withdraw() noexcept { due_ = false; }
  /// Runs it now, which answers those who have asked, too.
  void run() {
    due_ = false;
    job_();
  }

 private:
  QObject& owner_;
  std::function<void()> job_;
  bool due_ = false;
};

}  // namespace mov::app
