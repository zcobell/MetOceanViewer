// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <string>
#include <vector>

#include "mov/app/timer.hpp"
#include "mov/core/time.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/qt_drive.hpp"

using namespace std::chrono_literals;
using mov::app::QtTimerSource;
using mov::app::Timer;
using mov::test::ManualTime;

namespace {

// 2026-12-15T00:00:00Z
constexpr mov::core::Time start{std::chrono::sys_days{
    std::chrono::year{2026} / std::chrono::December / 15}};

}  // namespace

// ---- mov::test::ManualTime (tests/support), the app tests' time ----------

TEST_CASE("Manual time stands still until it is advanced",
          "[app][manual_time]") {
  ManualTime time{start};
  CHECK(time.now() == start);
  time.advance(1500ms);
  CHECK(time.now() == start + 1500ms);
  // Time never goes back.
  time.advance(-1s);
  CHECK(time.now() == start + 1500ms);
}

TEST_CASE("Manual timers fire in order of due time, then of start",
          "[app][manual_time]") {
  ManualTime time{start};
  std::vector<std::string> fired;
  std::vector<mov::core::Time> seen_at;
  const auto record = [&](const std::string& name) {
    return [&fired, &seen_at, &time, name] {
      fired.push_back(name);
      seen_at.push_back(time.now());
    };
  };
  const auto late = time.make_timer(record("late"));
  const auto tie_first = time.make_timer(record("tie first"));
  const auto tie_second = time.make_timer(record("tie second"));
  const auto beyond = time.make_timer(record("beyond"));
  late->start(300ms);
  tie_first->start(100ms);
  tie_second->start(100ms);
  beyond->start(2s);
  CHECK(time.active_timers() == 4);

  time.advance(1s);
  CHECK(fired == std::vector<std::string>{"tie first", "tie second", "late"});
  CHECK(seen_at == std::vector{start + 100ms, start + 100ms, start + 300ms});
  CHECK(time.now() == start + 1s);
  CHECK_FALSE(late->active());
  CHECK(beyond->active());
  CHECK(time.active_timers() == 1);

  // Due exactly at the end of an advance: it fires.
  time.advance(1s);
  CHECK(fired.back() == "beyond");
  CHECK(time.active_timers() == 0);
}

TEST_CASE("A manual timer fires once per start", "[app][manual_time]") {
  ManualTime time{start};
  int count = 0;
  const auto timer = time.make_timer([&count] { ++count; });
  CHECK_FALSE(timer->active());
  time.advance(1h);
  CHECK(count == 0);  // never started

  timer->start(10ms);
  time.advance(1h);
  CHECK(count == 1);
  time.advance(1h);
  CHECK(count == 1);  // single shot
}

TEST_CASE("Restarting a manual timer moves its deadline; stopping drops it",
          "[app][manual_time]") {
  ManualTime time{start};
  int count = 0;
  const auto timer = time.make_timer([&count] { ++count; });
  timer->start(100ms);
  time.advance(60ms);
  timer->start(100ms);  // now due at 160 ms, not 100 ms
  time.advance(60ms);
  CHECK(count == 0);
  time.advance(40ms);
  CHECK(count == 1);

  timer->start(100ms);
  timer->stop();
  CHECK_FALSE(timer->active());
  time.advance(1s);
  CHECK(count == 1);
  timer->stop();  // stopping a stopped timer does nothing
  CHECK_FALSE(timer->active());
}

TEST_CASE("A negative delay makes a manual timer due now",
          "[app][manual_time]") {
  ManualTime time{start};
  int count = 0;
  const auto timer = time.make_timer([&count] { ++count; });
  timer->start(-5s);
  time.advance(0ms);
  CHECK(count == 1);
  CHECK(time.now() == start);
}

TEST_CASE("A manual timer's callback may restart, start or destroy timers",
          "[app][manual_time]") {
  ManualTime time{start};
  std::vector<mov::core::Time> ticks;
  std::unique_ptr<Timer> ticker;
  ticker = time.make_timer([&] {
    ticks.push_back(time.now());
    if (ticks.size() < 3) {
      ticker->start(100ms);  // a repeating timer from a single shot
    }
  });
  std::unique_ptr<Timer> doomed;
  int doomed_count = 0;
  doomed = time.make_timer([&] {
    ++doomed_count;
    doomed.reset();  // destroys itself while its callback runs
  });
  ticker->start(100ms);
  doomed->start(150ms);

  time.advance(1s);
  CHECK(ticks == std::vector{start + 100ms, start + 200ms, start + 300ms});
  CHECK(doomed_count == 1);
  CHECK(doomed == nullptr);
  CHECK(time.active_timers() == 0);
}

TEST_CASE("Destroying a manual timer stops it; it may outlive the source",
          "[app][manual_time]") {
  int count = 0;
  std::unique_ptr<Timer> survivor;
  {
    ManualTime time{start};
    auto timer = time.make_timer([&count] { ++count; });
    timer->start(10ms);
    timer.reset();
    CHECK(time.active_timers() == 0);
    time.advance(1s);
    CHECK(count == 0);

    survivor = time.make_timer([&count] { ++count; });
    survivor->start(10ms);
  }
  CHECK(survivor->active());
  survivor->stop();
  CHECK_FALSE(survivor->active());
}

TEST_CASE("Manual time never goes back when a callback advances it",
          "[app][manual_time]") {
  ManualTime time{start};
  std::vector<mov::core::Time> seen_at;
  const auto early = time.make_timer([&] {
    seen_at.push_back(time.now());
    time.advance(500ms);  // re-entrant: moves the clock past `later`
  });
  const auto later = time.make_timer([&] { seen_at.push_back(time.now()); });
  early->start(100ms);
  later->start(200ms);

  time.advance(300ms);
  // `later` fired in the inner call, at its due time; the outer call ends
  // at the inner call's end, not at its own earlier one.
  CHECK(seen_at == std::vector{start + 100ms, start + 200ms});
  CHECK(time.now() == start + 600ms);
  CHECK(time.active_timers() == 0);
}

// ---- QtTimerSource, the application's timers ------------------------------

TEST_CASE("A Qt timer fires once from the event loop", "[app][timer]") {
  QtTimerSource source;
  int count = 0;
  const auto timer = source.make_timer([&count] { ++count; });
  CHECK_FALSE(timer->active());
  timer->start(1ms);
  CHECK(timer->active());
  CHECK(count == 0);  // not before the loop runs
  REQUIRE(mov::test::drive_until([&count] { return count == 1; }, 5s));
  CHECK_FALSE(timer->active());
  // Single shot: still one after the loop has run on.
  CHECK_FALSE(mov::test::drive_until([&count] { return count > 1; }, 50ms));
}

TEST_CASE("A stopped Qt timer does not fire; a negative delay is zero",
          "[app][timer]") {
  QtTimerSource source;
  int stopped_count = 0;
  int negative_count = 0;
  const auto stopped = source.make_timer([&] { ++stopped_count; });
  const auto negative = source.make_timer([&] { ++negative_count; });
  stopped->start(1ms);
  stopped->stop();
  CHECK_FALSE(stopped->active());
  negative->start(-1s);
  REQUIRE(mov::test::drive_until([&] { return negative_count == 1; }, 5s));
  CHECK(stopped_count == 0);
}

TEST_CASE("A Qt timer's callback may restart or destroy its timer",
          "[app][timer]") {
  QtTimerSource source;
  int ticks = 0;
  std::unique_ptr<Timer> ticker;
  ticker = source.make_timer([&] {
    if (++ticks < 3) {
      ticker->start(1ms);
    }
  });
  std::unique_ptr<Timer> doomed;
  int doomed_count = 0;
  doomed = source.make_timer([&] {
    ++doomed_count;
    doomed.reset();
  });
  ticker->start(1ms);
  doomed->start(1ms);
  REQUIRE(mov::test::drive_until(
      [&] { return ticks == 3 and doomed_count == 1; }, 5s));
  CHECK(doomed == nullptr);
  CHECK_FALSE(ticker->active());
}
