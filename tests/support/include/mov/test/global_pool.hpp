// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The global pool under a test's control: its size, and its threads held so
// that what is queued behind them waits. An order of events a test needs
// (a cancel before a pool stage ends), not a timing. Qt tests only.

#include <QFuture>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>
#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <vector>

#include "mov/test/qt_drive.hpp"

namespace mov::test {

/// The global pool, its size set for a test and given back after it.
class GlobalPool {
 public:
  explicit GlobalPool(int threads)
      : before_{QThreadPool::globalInstance()->maxThreadCount()} {
    QThreadPool::globalInstance()->setMaxThreadCount(threads);
  }
  GlobalPool(const GlobalPool&) = delete;
  GlobalPool& operator=(const GlobalPool&) = delete;
  GlobalPool(GlobalPool&&) = delete;
  GlobalPool& operator=(GlobalPool&&) = delete;
  // drive_until can throw only bad_alloc, which ends the test run anyway.
  // NOLINTNEXTLINE(bugprone-exception-escape)
  ~GlobalPool() {
    release();
    // Tasks left on it by a failed check must not outlive the test.
    (void)drive_until(
        [] { return QThreadPool::globalInstance()->activeThreadCount() == 0; },
        std::chrono::seconds{30});
    QThreadPool::globalInstance()->setMaxThreadCount(before_);
  }

  /// Takes `n` of its threads until release().
  void hold(int n) {
    for (int i = 0; i < n; ++i) {
      held_.push_back(
          QtConcurrent::run(QThreadPool::globalInstance(),
                            [started = started_, released = released_] {
                              started->fetch_add(1);
                              while (not released->load()) {
                                std::this_thread::yield();
                              }
                            }));
    }
  }
  /// How many of them it has.
  [[nodiscard]] int holding() const { return started_->load(); }
  void release() { released_->store(true); }

 private:
  int before_;
  std::shared_ptr<std::atomic<int>> started_ =
      std::make_shared<std::atomic<int>>(0);
  std::shared_ptr<std::atomic<bool>> released_ =
      std::make_shared<std::atomic<bool>>(false);
  std::vector<QFuture<void>> held_;
};

}  // namespace mov::test
