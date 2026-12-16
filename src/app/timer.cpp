// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/timer.hpp"

#include <QObject>
#include <QTimer>
#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>
#include <utility>

namespace mov::app {

namespace {

using std::chrono::milliseconds;

class QtTimer final : public Timer {
 public:
  explicit QtTimer(std::function<void()> on_fire)
      : on_fire_{
            std::make_shared<const std::function<void()>>(std::move(on_fire))} {
    timer_.setSingleShot(true);
    // Qt copes with a timer destroyed in its own timeout signal. The
    // callback is copied first, so one that destroys its timer still runs
    // to its end.
    QObject::connect(&timer_, &QTimer::timeout, &timer_, [this] {
      const std::shared_ptr<const std::function<void()>> callback = on_fire_;
      (*callback)();
    });
  }

  void start(milliseconds delay) override {
    timer_.start(std::max(delay, milliseconds{0}));
  }
  void stop() override { timer_.stop(); }
  [[nodiscard]] bool active() const override { return timer_.isActive(); }

 private:
  std::shared_ptr<const std::function<void()>> on_fire_;
  QTimer timer_;
};

}  // namespace

std::unique_ptr<Timer> QtTimerSource::make_timer(
    std::function<void()> on_fire) {
  return std::make_unique<QtTimer>(std::move(on_fire));
}

}  // namespace mov::app
