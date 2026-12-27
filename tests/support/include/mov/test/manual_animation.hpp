// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Used by tests that link Qt6::Core.

#include <QAnimationDriver>
#include <QObject>
#include <algorithm>
#include <chrono>
#include <concepts>
#include <stdexcept>
#include <utility>

#include "mov/test/message_capture.hpp"
#include "mov/test/qt_drive.hpp"

namespace mov::test {

/// The clock of every animation in the program, QML's too, while it lives:
/// they move when the test says so, by as much as it says.
///
/// Qt takes one clock and keeps the first. Its threaded render loop (GPU tests)
/// brings one with the first window, for good: such a test runs in a process
/// without other windows before it (the ctest part mov_ui_tests_chart_motion).
/// The constructor throws std::logic_error when it comes too late.
class ManualAnimation final : public QAnimationDriver {
 public:
  ManualAnimation() {
    const MessageCapture messages;
    install();
    if (messages.any_contains("driver already installed")) {
      throw std::logic_error("ManualAnimation: Qt has another clock already");
    }
  }
  ManualAnimation(const ManualAnimation&) = delete;
  ManualAnimation& operator=(const ManualAnimation&) = delete;
  ManualAnimation(ManualAnimation&&) = delete;
  ManualAnimation& operator=(ManualAnimation&&) = delete;
  ~ManualAnimation() override { uninstall(); }

  /// Since Qt started the driver, which it does for the first of the animations
  /// that run at a time.
  [[nodiscard]] qint64 elapsed() const override {
    return (now_ - started_).count();
  }

  /// How much more time than passed here an animation may have had: when it
  /// starts while no other runs, Qt gives it what its own clock is behind, in
  /// real time (QUnifiedTimer).
  static constexpr std::chrono::milliseconds slack{50};

  /// `by` passes, in the steps of a screen's frames: an animation that starts
  /// another one meanwhile finds its time too. Qt counts an animation's time
  /// from the next turn of the event loop after its start, which comes first.
  void pass(std::chrono::milliseconds by) {
    using std::chrono::milliseconds;
    constexpr milliseconds frame{10};
    for (milliseconds left = by; left > milliseconds::zero(); left -= frame) {
      static_cast<void>(drive_until(
          [turned = false]() mutable { return std::exchange(turned, true); },
          std::chrono::seconds{5}));
      now_ += std::min(frame, left);
      // Without an animation this would start the driver, and the next
      // animation would have the idle time behind it.
      if (isRunning()) {
        advanceAnimation();
      }
    }
  }

  /// Time passes until `done()`, a second of it at most: longer than anything
  /// here takes. Returns whether `done()` is true.
  template <std::predicate P>
  [[nodiscard]] bool pass_until(P done) {
    using std::chrono::milliseconds;
    constexpr milliseconds step{10};
    for (milliseconds left{1000}; left > milliseconds::zero() and not done();
         left -= step) {
      pass(step);
    }
    return done();
  }

 protected:
  void start() override {
    started_ = now_;
    QAnimationDriver::start();
  }

 private:
  std::chrono::milliseconds now_{0};
  std::chrono::milliseconds started_{0};
};

}  // namespace mov::test
