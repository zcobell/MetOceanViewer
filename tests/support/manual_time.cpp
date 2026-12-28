// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/test/manual_time.hpp"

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

#include "mov/app/timer.hpp"
#include "mov/core/time.hpp"

// Named, not anonymous: ManualTimeState, declared in the header, holds
// pointers to the timer type.
namespace mov::test::manual_time_impl {
class ManualTimer;
}  // namespace mov::test::manual_time_impl

namespace mov::test {

// A timer registers itself here when it is made and leaves when it is
// destroyed.
struct ManualTimeState {
  core::Time now;
  std::uint64_t next_start_order = 0;  // orders timers due at the same time
  std::vector<manual_time_impl::ManualTimer*> timers;
};

}  // namespace mov::test

namespace mov::test::manual_time_impl {

using std::chrono::milliseconds;

// Shared with each call in flight, so a callback that destroys its own
// timer still runs to its end.
using Callback = std::shared_ptr<const std::function<void()>>;

class ManualTimer final : public app::Timer {
 public:
  ManualTimer(std::shared_ptr<ManualTimeState> state,
              std::function<void()> on_fire)
      : state_{std::move(state)},
        on_fire_{
            std::make_shared<const std::function<void()>>(std::move(on_fire))} {
    state_->timers.push_back(this);
  }
  ManualTimer(const ManualTimer&) = delete;
  ManualTimer& operator=(const ManualTimer&) = delete;
  ManualTimer(ManualTimer&&) = delete;
  ManualTimer& operator=(ManualTimer&&) = delete;
  ~ManualTimer() override { std::erase(state_->timers, this); }

  void start(milliseconds delay) override {
    due_ = Due{.at = state_->now + std::max(delay, milliseconds{0}),
               .start_order = state_->next_start_order++};
  }
  void stop() override { due_.reset(); }
  [[nodiscard]] bool active() const override { return due_.has_value(); }

  struct Due {
    core::Time at;
    std::uint64_t start_order;
    friend auto operator<=>(const Due&, const Due&) = default;
  };
  [[nodiscard]] const std::optional<Due>& due() const { return due_; }

  struct Firing {
    core::Time at;      // the due time
    Callback callback;  // to be called after the timer is marked fired
  };
  // Marks the timer fired; nullopt if it was not running.
  [[nodiscard]] std::optional<Firing> take_firing() {
    return std::exchange(due_, std::nullopt).transform([this](const Due& due) {
      return Firing{.at = due.at, .callback = on_fire_};
    });
  }

 private:
  std::shared_ptr<ManualTimeState> state_;
  Callback on_fire_;
  std::optional<Due> due_;
};

}  // namespace mov::test::manual_time_impl

namespace mov::test {

using manual_time_impl::ManualTimer;
using std::chrono::milliseconds;

ManualTime::ManualTime(core::Time start)
    : state_{std::make_shared<ManualTimeState>(ManualTimeState{
          .now = start, .next_start_order = 0, .timers = {}})} {}

std::unique_ptr<app::Timer> ManualTime::make_timer(
    std::function<void()> on_fire) {
  return std::make_unique<ManualTimer>(state_, std::move(on_fire));
}

core::Time ManualTime::now() const { return state_->now; }

namespace {

/// The timer due first by `end`, or null.
ManualTimer* next_due(const ManualTimeState& state, core::Time end) {
  auto due_by_end =
      state.timers | std::views::filter([end](const ManualTimer* timer) {
        return timer->due() and timer->due()->at <= end;
      });
  const auto next = std::ranges::min_element(
      due_by_end, {}, [](const ManualTimer* timer) { return *timer->due(); });
  return next == due_by_end.end() ? nullptr : *next;
}

void fire(ManualTimeState& state, ManualTimer& timer) {
  if (const auto firing = timer.take_firing()) {
    // Never back: a running timer is due no earlier than now, and an
    // advance() a callback makes fires every timer due by its end.
    state.now = firing->at;
    (*firing->callback)();
  }
}

}  // namespace

void ManualTime::advance(milliseconds by) {
  const core::Time end = state_->now + std::max(by, milliseconds{0});
  // One timer at a time: a callback may start, stop or destroy any timer,
  // so the next one is looked up again after each.
  while (ManualTimer* const timer = next_due(*state_, end)) {
    fire(*state_, *timer);
  }
  // A re-entrant advance() may have ended past this call's end.
  state_->now = std::max(state_->now, end);
}

bool ManualTime::fire_one() {
  ManualTimer* const timer = next_due(*state_, state_->now);
  if (timer == nullptr) {
    return false;
  }
  fire(*state_, *timer);
  return true;
}

std::size_t ManualTime::active_timers() const {
  return static_cast<std::size_t>(std::ranges::count_if(
      state_->timers,
      [](const ManualTimer* timer) { return timer->active(); }));
}

}  // namespace mov::test
