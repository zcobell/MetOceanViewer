// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// SerialQueue (docs/gui-design.md §3.4): order and priority, clear, stop
// and the stop token, the destructor (drains, cancels nothing), and
// run_guarded. A task that must stay running until the test lets it go
// spins on an atomic (the no_blocking_calls gate allows no wait); the test
// thread waits only through drive_until.

#include <QFuture>
#include <QObject>
#include <QThreadPool>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "mov/core/stop_token.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/test/qt_drive.hpp"

namespace {

using namespace std::chrono_literals;
using mov::core::StopToken;
using mov::providers::SerialQueue;
using mov::providers::take_finished;
using mov::providers::Thrown;
using Priority = SerialQueue::Priority;

/// The names of the tasks that ran, in the order they ran.
class Ran {
 public:
  void add(std::string name) {
    const std::scoped_lock lock{mutex_};
    names_.push_back(std::move(name));
  }
  [[nodiscard]] std::vector<std::string> names() const {
    const std::scoped_lock lock{mutex_};
    return names_;
  }

 private:
  mutable std::mutex mutex_;
  std::vector<std::string> names_;
};

/// A task that runs until the test releases it or its future is cancelled.
struct Gate {
  std::atomic<bool> started{false};
  std::atomic<bool> released{false};

  /// The task: true when released, false when stopped.
  [[nodiscard]] auto task() {
    return [this](const StopToken& stop) noexcept {
      started = true;
      while (not released and not stop.stop_requested()) {
        std::this_thread::yield();
      }
      return released.load();
    };
  }
  /// Posts the task and waits until the queue's thread runs it.
  [[nodiscard]] QFuture<bool> hold(SerialQueue& queue) {
    QFuture<bool> f = queue.post(Priority::normal, task());
    REQUIRE(mov::test::drive_until([this] { return started.load(); }, 30s));
    return f;
  }
};

/// A task that records its name and returns it.
[[nodiscard]] auto named(Ran& ran, std::string name) {
  return [&ran, name = std::move(name)](const StopToken&) noexcept {
    ran.add(name);
    return name;
  };
}

/// Drives the loop until `f` has finished.
template <class T>
void await(const QFuture<T>& f) {
  REQUIRE(mov::test::drive_until([&] { return f.isFinished(); }, 30s));
}

}  // namespace

TEST_CASE("a SerialQueue runs high tasks first, each kind in post order",
          "[providers][serial_queue]") {
  SerialQueue queue;
  Ran ran;
  Gate gate;
  QFuture<bool> held = gate.hold(queue);
  const QFuture<std::string> n1 =
      queue.post(Priority::normal, named(ran, "n1"));
  const QFuture<std::string> h1 = queue.post(Priority::high, named(ran, "h1"));
  const QFuture<std::string> n2 =
      queue.post(Priority::normal, named(ran, "n2"));
  QFuture<std::string> h2 = queue.post(Priority::high, named(ran, "h2"));
  gate.released = true;
  await(n2);
  CHECK(ran.names() == std::vector<std::string>{"h1", "h2", "n1", "n2"});
  CHECK(take_finished(held));
  CHECK(take_finished(h2) == "h2");
}

TEST_CASE("clear cancels every task not yet running, and nothing else",
          "[providers][serial_queue]") {
  SerialQueue queue;
  Ran ran;
  Gate gate;
  QFuture<bool> held = gate.hold(queue);
  const QFuture<std::string> a = queue.post(Priority::normal, named(ran, "a"));
  const QFuture<std::string> b = queue.post(Priority::high, named(ran, "b"));
  queue.clear();
  // Cancelled and finished at once, before the running task ends.
  CHECK(a.isFinished());
  CHECK(a.isCanceled());
  CHECK(b.isCanceled());
  CHECK(not held.isCanceled());
  QFuture<std::string> after = queue.post(Priority::normal, named(ran, "c"));
  gate.released = true;
  await(after);
  CHECK(take_finished(after) == "c");
  CHECK(take_finished(held));
  CHECK(ran.names() == std::vector<std::string>{"c"});
}

TEST_CASE("a cleared task's consumer is not called",
          "[providers][serial_queue]") {
  SerialQueue queue;
  Ran ran;
  Gate gate;
  const QFuture<bool> held = gate.hold(queue);
  QObject context;
  bool called = false;
  const QFuture<void> consumer =
      queue.post(Priority::normal, named(ran, "a"))
          .then(&context, [&](const QFuture<std::string>&) { called = true; });
  queue.clear();
  gate.released = true;
  await(held);
  await(consumer);
  CHECK(consumer.isCanceled());
  CHECK(not called);
}

TEST_CASE("stop cancels the running task, which sees it through its token",
          "[providers][serial_queue]") {
  SerialQueue queue;
  Ran ran;
  Gate gate;
  const QFuture<bool> held = gate.hold(queue);
  QFuture<std::string> next = queue.post(Priority::normal, named(ran, "next"));
  queue.stop();
  await(held);
  CHECK(held.isCanceled());
  CHECK(held.resultCount() == 0);
  // The queue goes on with what is queued.
  await(next);
  CHECK(take_finished(next) == "next");
}

TEST_CASE("stop on an idle queue does nothing", "[providers][serial_queue]") {
  SerialQueue queue;
  Ran ran;
  QFuture<std::string> done = queue.post(Priority::normal, named(ran, "done"));
  await(done);
  queue.stop();
  CHECK(not done.isCanceled());
  CHECK(take_finished(done) == "done");
}

TEST_CASE("cancel on a task's own future reaches its token",
          "[providers][serial_queue]") {
  SerialQueue queue;
  Gate gate;
  QFuture<bool> held = gate.hold(queue);
  held.cancel();
  await(held);
  CHECK(held.isCanceled());
  CHECK(not gate.released);
}

TEST_CASE("a task cancelled before it starts never runs",
          "[providers][serial_queue]") {
  SerialQueue queue;
  Ran ran;
  Gate gate;
  QFuture<bool> held = gate.hold(queue);
  QFuture<std::string> a = queue.post(Priority::normal, named(ran, "a"));
  a.cancel();
  const QFuture<std::string> b = queue.post(Priority::normal, named(ran, "b"));
  gate.released = true;
  await(b);
  CHECK(a.isFinished());
  CHECK(a.isCanceled());
  CHECK(ran.names() == std::vector<std::string>{"b"});
  CHECK(take_finished(held));
}

TEST_CASE("a void task", "[providers][serial_queue]") {
  SerialQueue queue;
  Ran ran;
  const QFuture<void> f = queue.post(
      Priority::normal, [&](const StopToken&) noexcept { ran.add("void"); });
  await(f);
  CHECK(not f.isCanceled());
  CHECK(ran.names() == std::vector<std::string>{"void"});
}

TEST_CASE("a task may post to its own queue", "[providers][serial_queue]") {
  SerialQueue queue;
  Ran ran;
  QFuture<QFuture<std::string>> outer =
      queue.post(Priority::normal, [&](const StopToken&) noexcept {
        ran.add("outer");
        return queue.post(Priority::normal, named(ran, "inner"));
      });
  await(outer);
  QFuture<std::string> inner = take_finished(outer);
  await(inner);
  CHECK(take_finished(inner) == "inner");
  CHECK(ran.names() == std::vector<std::string>{"outer", "inner"});
}

TEST_CASE("the destructor runs every queued task and cancels none",
          "[providers][serial_queue]") {
  Ran ran;
  Gate gate;
  QFuture<bool> held;
  QFuture<std::string> dropped;
  QFuture<std::string> late;
  QFuture<std::string> last;
  {
    SerialQueue queue;
    held = gate.hold(queue);
    dropped = queue.post(Priority::normal, named(ran, "dropped"));
    queue.clear();
    late = queue.post(Priority::normal, named(ran, "late"));
    last = queue.post(Priority::normal, named(ran, "last"));
    gate.released = true;
    // The queue goes here, with "late" and "last" queued behind the
    // running task: its destructor runs them.
  }
  CHECK(held.isFinished());
  CHECK(take_finished(held));
  CHECK(dropped.isCanceled());
  REQUIRE(late.isFinished());
  CHECK(not late.isCanceled());
  CHECK(take_finished(late) == "late");
  REQUIRE(last.isFinished());
  CHECK(take_finished(last) == "last");
  CHECK(ran.names() == std::vector<std::string>{"late", "last"});
}

TEST_CASE("guarded turns a throw into on_throw's value",
          "[providers][guarded]") {
  auto on_throw = [](Thrown t) {
    return t == Thrown::out_of_memory ? std::string{"oom"}
                                      : std::string{"other"};
  };
  auto fine = [] { return std::string{"fine"}; };
  CHECK(mov::providers::guarded(fine, on_throw) == "fine");
  auto oom = []() -> std::string { throw std::bad_alloc{}; };
  CHECK(mov::providers::guarded(oom, on_throw) == "oom");
  auto other = []() -> std::string { throw std::runtime_error{"x"}; };
  CHECK(mov::providers::guarded(other, on_throw) == "other");
}

TEST_CASE("run_guarded: a task that throws finishes with on_throw's value",
          "[providers][guarded][serial_queue]") {
  const auto on_throw = [](Thrown t) {
    return t == Thrown::out_of_memory ? -1 : -2;
  };
  SECTION("on a SerialQueue") {
    SerialQueue queue;
    QFuture<int> oom = mov::providers::run_guarded(
        queue, Priority::normal,
        [](const StopToken&) -> int { throw std::bad_alloc{}; }, on_throw);
    QFuture<int> other = mov::providers::run_guarded(
        queue, Priority::normal,
        [](const StopToken&) -> int { throw std::logic_error{"x"}; }, on_throw);
    QFuture<int> fine = mov::providers::run_guarded(
        queue, Priority::normal, [](const StopToken&) { return 7; }, on_throw);
    await(fine);
    CHECK(take_finished(oom) == -1);
    CHECK(take_finished(other) == -2);
    CHECK(take_finished(fine) == 7);
  }
  SECTION("on a thread pool") {
    QFuture<int> f = mov::providers::run_guarded(
        *QThreadPool::globalInstance(), []() -> int { throw std::bad_alloc{}; },
        on_throw);
    await(f);
    CHECK(take_finished(f) == -1);
  }
}
