// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Frames on the screen, one by one, for the chart's GUI tests and its bench.

#include <QElapsedTimer>
#include <QObject>
#include <QQuickWindow>
#include <chrono>
#include <cstdint>

#include "mov/test/qt_drive.hpp"

namespace mov::test {

/// Counts the window's swapped frames and when each was swapped, on the GUI
/// thread. Under the threaded render loop frameSwapped is emitted on the
/// render thread; connected to `context_`, a GUI-thread object, it is queued
/// to the GUI thread (which drive_until spins), and destroying `context_`
/// drops any swap still queued, so nothing touches the counter once it is
/// gone. The timestamps are when the GUI thread hears of a swap.
class FrameCounter {
 public:
  explicit FrameCounter(QQuickWindow& window) : window_{&window} {
    clock_.start();
    QObject::connect(&window, &QQuickWindow::frameSwapped, &context_,
                     [this] { swapped(); });
  }
  FrameCounter(const FrameCounter&) = delete;
  FrameCounter& operator=(const FrameCounter&) = delete;
  FrameCounter(FrameCounter&&) = delete;
  FrameCounter& operator=(FrameCounter&&) = delete;
  ~FrameCounter() = default;

  [[nodiscard]] int count() const { return count_; }

  /// Nanoseconds since the counter was made (its clock).
  [[nodiscard]] std::int64_t now_ns() const { return clock_.nsecsElapsed(); }
  /// When the last frame counted was swapped, on now_ns()'s clock.
  [[nodiscard]] std::int64_t last_swap_ns() const { return last_swap_ns_; }

  /// Asks for frames until `frames` more have been swapped, running the
  /// event loop (drive_until); false after `timeout`. The next frame is
  /// asked for as each swap is heard of, never once the target is reached.
  [[nodiscard]] bool drive(int frames, std::chrono::milliseconds timeout =
                                           std::chrono::seconds{10}) {
    target_ = count_ + frames;
    return drive_until(
        [this] {
          if (count_ >= target_) {
            return true;
          }
          window_->update();
          return false;
        },
        timeout);
  }

 private:
  void swapped() {
    last_swap_ns_ = clock_.nsecsElapsed();
    ++count_;
    if (count_ < target_) {
      window_->update();
    }
  }

  QQuickWindow* window_;
  QElapsedTimer clock_;
  int count_ = 0;
  int target_ = 0;
  std::int64_t last_swap_ns_ = 0;
  // Last: destroyed first, so no queued swap outlives the members above.
  QObject context_;
};

}  // namespace mov::test
