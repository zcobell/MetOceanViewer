// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/timer.hpp"

#include <QObject>
#include <QTimer>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/core/time.hpp"

namespace mov::app {

namespace {

using std::chrono::milliseconds;

// The callback is shared with each call in flight, so a callback that
// destroys its own timer still runs to its end.
using Callback = std::shared_ptr<const std::function<void()>>;

class QtTimer final : public Timer {
 public:
  explicit QtTimer(std::function<void()> fired)
      : fired_{
            std::make_shared<const std::function<void()>>(std::move(fired))} {
    timer_.setSingleShot(true);
    // Qt copes with a timer destroyed in its own timeout signal.
    QObject::connect(&timer_, &QTimer::timeout, &timer_, [this] {
      const Callback callback = fired_;
      (*callback)();
    });
  }

  void start(milliseconds delay) override {
    timer_.start(std::max(delay, milliseconds{0}));
  }
  void stop() override { timer_.stop(); }
  [[nodiscard]] bool active() const override { return timer_.isActive(); }

 private:
  Callback fired_;
  QTimer timer_;
};

}  // namespace

std::unique_ptr<Timer> QtTimerSource::make_timer(std::function<void()> fired) {
  return std::make_unique<QtTimer>(std::move(fired));
}

// ---- manual time ------------------------------------------------------------

namespace {
class ManualTimer;
}  // namespace

namespace detail {

// The clock and the timers alive on it. A timer registers itself when it
// is made and leaves when it is destroyed.
struct ManualTime {
  core::Time now;
  std::uint64_t starts = 0;  // orders timers due at the same time
  std::vector<ManualTimer*> timers;
};

}  // namespace detail

namespace {

class ManualTimer final : public Timer {
 public:
  ManualTimer(std::shared_ptr<detail::ManualTime> time,
              std::function<void()> fired)
      : time_{std::move(time)},
        fired_{
            std::make_shared<const std::function<void()>>(std::move(fired))} {
    time_->timers.push_back(this);
  }
  ManualTimer(const ManualTimer&) = delete;
  ManualTimer& operator=(const ManualTimer&) = delete;
  ManualTimer(ManualTimer&&) = delete;
  ManualTimer& operator=(ManualTimer&&) = delete;
  ~ManualTimer() override { std::erase(time_->timers, this); }

  void start(milliseconds delay) override {
    due_ = Due{.at = time_->now + std::max(delay, milliseconds{0}),
               .start = time_->starts++};
  }
  void stop() override { due_.reset(); }
  [[nodiscard]] bool active() const override { return due_.has_value(); }

  struct Due {
    core::Time at;
    std::uint64_t start;
    friend auto operator<=>(const Due&, const Due&) = default;
  };
  [[nodiscard]] const std::optional<Due>& due() const { return due_; }

  struct Firing {
    core::Time at;      // the due time
    Callback callback;  // to be called after the timer is marked fired
  };
  // Marks the timer fired; nullopt if it was not running.
  [[nodiscard]] std::optional<Firing> take_fire() {
    return std::exchange(due_, std::nullopt).transform([this](const Due& due) {
      return Firing{.at = due.at, .callback = fired_};
    });
  }

 private:
  std::shared_ptr<detail::ManualTime> time_;
  Callback fired_;
  std::optional<Due> due_;
};

}  // namespace

ManualTimerSource::ManualTimerSource(core::Time start)
    : time_{std::make_shared<detail::ManualTime>(
          detail::ManualTime{.now = start, .starts = 0, .timers = {}})} {}

std::unique_ptr<Timer> ManualTimerSource::make_timer(
    std::function<void()> fired) {
  return std::make_unique<ManualTimer>(time_, std::move(fired));
}

core::Time ManualTimerSource::now() const { return time_->now; }

void ManualTimerSource::advance(milliseconds by) {
  const core::Time end = time_->now + std::max(by, milliseconds{0});
  // One timer at a time: a callback may start, stop or destroy any timer,
  // so the next one is looked up again after each.
  const auto next_due = [this, end]() -> ManualTimer* {
    auto due_by_end =
        time_->timers | std::views::filter([end](const ManualTimer* timer) {
          return timer->due() and timer->due()->at <= end;
        });
    const auto next = std::ranges::min_element(
        due_by_end, {}, [](const ManualTimer* timer) { return *timer->due(); });
    return next == due_by_end.end() ? nullptr : *next;
  };
  while (ManualTimer* const timer = next_due()) {
    if (const auto firing = timer->take_fire()) {
      time_->now = firing->at;
      (*firing->callback)();
    }
  }
  time_->now = end;
}

std::size_t ManualTimerSource::active_timers() const {
  return static_cast<std::size_t>(std::ranges::count_if(
      time_->timers, [](const ManualTimer* timer) { return timer->active(); }));
}

}  // namespace mov::app
