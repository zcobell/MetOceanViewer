// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// SerialQueue (docs/gui-design.md §3.4): order and priority, TaskStop,
// clear and cancel_all, the stop token, the destructor (drain or cancel,
// posts during the join), the thread's name, run_guarded, and a [stress]
// case. A task that must stay running until the test lets it go spins on
// an atomic (the no_blocking_calls gate allows no wait); the test thread
// waits only through drive_until.

#include <QFuture>
#include <QObject>
#include <QString>
#include <QThread>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include "mov/core/stop_token.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/serial_queue.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/test/qt_drive.hpp"

namespace {

using namespace std::chrono_literals;
using mov::core::StopToken;
using mov::fetch::Thrown;
using mov::providers::Posted;
using mov::providers::SerialQueue;
using mov::providers::take_finished;
using mov::providers::TaskStop;
using OnDestroy = SerialQueue::OnDestroy;
using Priority = SerialQueue::Priority;

const QString test_thread = QStringLiteral("mov.test.queue");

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
  [[nodiscard]] Posted<bool> hold(SerialQueue& queue) {
    Posted<bool> p = queue.post(Priority::normal, task());
    REQUIRE(mov::test::drive_until([this] { return started.load(); }, 30s));
    return p;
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

/// Posts itself again each time it runs, until the queue refuses.
struct Repost {
  SerialQueue* queue;
  std::shared_ptr<std::atomic<int>> runs;
  void operator()(const StopToken& /*unused*/) noexcept {
    ++*runs;
    std::ignore = queue->post(Priority::normal, *this);
  }
};

}  // namespace

TEST_CASE("a SerialQueue runs high tasks first, each kind in post order",
          "[providers][serial_queue]") {
  SerialQueue queue{OnDestroy::drain, test_thread};
  Ran ran;
  Gate gate;
  Posted<bool> held = gate.hold(queue);
  std::ignore = queue.post(Priority::normal, named(ran, "n1"));
  std::ignore = queue.post(Priority::high, named(ran, "h1"));
  const Posted<std::string> n2 = queue.post(Priority::normal, named(ran, "n2"));
  Posted<std::string> h2 = queue.post(Priority::high, named(ran, "h2"));
  gate.released = true;
  await(n2.result);
  CHECK(ran.names() == std::vector<std::string>{"h1", "h2", "n1", "n2"});
  CHECK(take_finished(held.result));
  CHECK(take_finished(h2.result) == "h2");
}

TEST_CASE("the queue's thread carries its name", "[providers][serial_queue]") {
  SerialQueue queue{OnDestroy::drain, test_thread};
  Posted<QString> name =
      queue.post(Priority::normal, [](const StopToken&) noexcept {
        return QThread::currentThread()->objectName();
      });
  await(name.result);
  CHECK(take_finished(name.result) == test_thread);
}

TEST_CASE("TaskStop takes a queued task out at once",
          "[providers][serial_queue]") {
  SerialQueue queue{OnDestroy::drain, test_thread};
  Ran ran;
  Gate gate;
  Posted<bool> held = gate.hold(queue);
  const Posted<std::string> a = queue.post(Priority::normal, named(ran, "a"));
  Posted<std::string> b = queue.post(Priority::normal, named(ran, "b"));
  a.stop.cancel();
  // Finished cancelled before the running task ends: no wait for the
  // worker.
  CHECK(a.result.isFinished());
  CHECK(a.result.isCanceled());
  CHECK(not b.result.isFinished());
  gate.released = true;
  await(b.result);
  CHECK(take_finished(b.result) == "b");
  CHECK(take_finished(held.result));
  CHECK(ran.names() == std::vector<std::string>{"b"});
}

TEST_CASE("TaskStop cancels its running task, which sees it through its token",
          "[providers][serial_queue]") {
  SerialQueue queue{OnDestroy::drain, test_thread};
  Ran ran;
  Gate gate;
  const Posted<bool> held = gate.hold(queue);
  const Posted<std::string> next =
      queue.post(Priority::normal, named(ran, "next"));
  next.stop.cancel();  // not this one: it is queued, and goes
  const Posted<std::string> last =
      queue.post(Priority::normal, named(ran, "last"));
  held.stop.cancel();
  await(held.result);
  CHECK(held.result.isCanceled());
  CHECK(held.result.resultCount() == 0);
  CHECK(not gate.released);
  // The queue goes on with what is queued.
  await(last.result);
  CHECK(not last.result.isCanceled());
  CHECK(next.result.isCanceled());
  CHECK(ran.names() == std::vector<std::string>{"last"});
}

TEST_CASE("TaskStop drops a queued task, and leaves it once it runs",
          "[providers][serial_queue]") {
  SerialQueue queue{OnDestroy::drain, test_thread};
  Ran ran;
  Gate gate;
  Posted<bool> held = gate.hold(queue);
  const Posted<std::string> a = queue.post(Priority::normal, named(ran, "a"));
  CHECK(a.stop.drop_if_queued());
  CHECK(a.result.isFinished());
  CHECK(a.result.isCanceled());
  CHECK_FALSE(a.stop.drop_if_queued());  // gone
  // The running one goes on, and ends in its value.
  CHECK_FALSE(held.stop.drop_if_queued());
  CHECK_FALSE(held.result.isCanceled());
  gate.released = true;
  await(held.result);
  CHECK(take_finished(held.result));
  CHECK(ran.names().empty());
  CHECK_FALSE(TaskStop{}.drop_if_queued());
}

TEST_CASE("TaskStop leaves a finished task, and others, alone",
          "[providers][serial_queue]") {
  Ran ran;
  Posted<std::string> done;
  {
    SerialQueue queue{OnDestroy::drain, test_thread};
    done = queue.post(Priority::normal, named(ran, "done"));
    await(done.result);
    Gate gate;
    const Posted<bool> held = gate.hold(queue);
    done.stop.cancel();  // finished: nothing; the running task is another's
    CHECK(not held.result.isCanceled());
    gate.released = true;
    await(held.result);
    CHECK(not held.result.isCanceled());
  }
  done.stop.cancel();  // the queue is gone: nothing
  CHECK(not done.result.isCanceled());
  CHECK(take_finished(done.result) == "done");
  TaskStop{}.cancel();  // a default stop stops nothing
}

TEST_CASE("clear cancels every task not yet running, and nothing else",
          "[providers][serial_queue]") {
  SerialQueue queue{OnDestroy::drain, test_thread};
  Ran ran;
  Gate gate;
  Posted<bool> held = gate.hold(queue);
  const Posted<std::string> a = queue.post(Priority::normal, named(ran, "a"));
  const Posted<std::string> b = queue.post(Priority::high, named(ran, "b"));
  queue.clear();
  // Cancelled and finished at once, before the running task ends.
  CHECK(a.result.isFinished());
  CHECK(a.result.isCanceled());
  CHECK(b.result.isCanceled());
  CHECK(not held.result.isCanceled());
  Posted<std::string> after = queue.post(Priority::normal, named(ran, "c"));
  gate.released = true;
  await(after.result);
  CHECK(take_finished(after.result) == "c");
  CHECK(take_finished(held.result));
  CHECK(ran.names() == std::vector<std::string>{"c"});
}

TEST_CASE("cancel_all cancels the queued tasks and the running one",
          "[providers][serial_queue]") {
  SerialQueue queue{OnDestroy::drain, test_thread};
  Ran ran;
  Gate gate;
  const Posted<bool> held = gate.hold(queue);
  const Posted<std::string> a = queue.post(Priority::normal, named(ran, "a"));
  queue.cancel_all();
  CHECK(a.result.isCanceled());
  await(held.result);
  CHECK(held.result.isCanceled());
  CHECK(held.result.resultCount() == 0);
  Posted<std::string> after = queue.post(Priority::normal, named(ran, "after"));
  await(after.result);
  CHECK(take_finished(after.result) == "after");
  CHECK(ran.names() == std::vector<std::string>{"after"});
}

TEST_CASE("a cleared task's consumer is not called",
          "[providers][serial_queue]") {
  SerialQueue queue{OnDestroy::drain, test_thread};
  Ran ran;
  Gate gate;
  const Posted<bool> held = gate.hold(queue);
  QObject context;
  bool called = false;
  const QFuture<void> consumer =
      queue.post(Priority::normal, named(ran, "a"))
          .result.then(&context,
                       [&](const QFuture<std::string>&) { called = true; });
  queue.clear();
  gate.released = true;
  await(held.result);
  await(consumer);
  CHECK(consumer.isCanceled());
  CHECK(not called);
}

TEST_CASE("cancel on a task's own future reaches its token",
          "[providers][serial_queue]") {
  SerialQueue queue{OnDestroy::drain, test_thread};
  Gate gate;
  Posted<bool> held = gate.hold(queue);
  held.result.cancel();
  await(held.result);
  CHECK(held.result.isCanceled());
  CHECK(not gate.released);
}

TEST_CASE("a task cancelled before it starts never runs",
          "[providers][serial_queue]") {
  SerialQueue queue{OnDestroy::drain, test_thread};
  Ran ran;
  Gate gate;
  Posted<bool> held = gate.hold(queue);
  Posted<std::string> a = queue.post(Priority::normal, named(ran, "a"));
  a.result.cancel();
  const Posted<std::string> b = queue.post(Priority::normal, named(ran, "b"));
  gate.released = true;
  await(b.result);
  CHECK(a.result.isFinished());
  CHECK(a.result.isCanceled());
  CHECK(ran.names() == std::vector<std::string>{"b"});
  CHECK(take_finished(held.result));
}

TEST_CASE("a void task", "[providers][serial_queue]") {
  SerialQueue queue{OnDestroy::drain, test_thread};
  Ran ran;
  const Posted<void> f = queue.post(
      Priority::normal, [&](const StopToken&) noexcept { ran.add("void"); });
  await(f.result);
  CHECK(not f.result.isCanceled());
  CHECK(ran.names() == std::vector<std::string>{"void"});
}

TEST_CASE("a task may post to its own queue", "[providers][serial_queue]") {
  SerialQueue queue{OnDestroy::drain, test_thread};
  Ran ran;
  Posted<QFuture<std::string>> outer =
      queue.post(Priority::normal, [&](const StopToken&) noexcept {
        ran.add("outer");
        return queue.post(Priority::normal, named(ran, "inner")).result;
      });
  await(outer.result);
  QFuture<std::string> inner = take_finished(outer.result);
  await(inner);
  CHECK(take_finished(inner) == "inner");
  CHECK(ran.names() == std::vector<std::string>{"outer", "inner"});
}

TEST_CASE("OnDestroy::drain runs every queued task and cancels none",
          "[providers][serial_queue]") {
  Ran ran;
  Gate gate;
  Posted<bool> held;
  Posted<std::string> dropped;
  Posted<std::string> late;
  Posted<std::string> last;
  {
    SerialQueue queue{OnDestroy::drain, test_thread};
    held = gate.hold(queue);
    dropped = queue.post(Priority::normal, named(ran, "dropped"));
    queue.clear();
    late = queue.post(Priority::normal, named(ran, "late"));
    last = queue.post(Priority::normal, named(ran, "last"));
    gate.released = true;
    // The queue goes here, with "late" and "last" queued behind the
    // running task: its destructor runs them.
  }
  CHECK(held.result.isFinished());
  CHECK(take_finished(held.result));
  CHECK(dropped.result.isCanceled());
  REQUIRE(late.result.isFinished());
  CHECK(not late.result.isCanceled());
  CHECK(take_finished(late.result) == "late");
  REQUIRE(last.result.isFinished());
  CHECK(take_finished(last.result) == "last");
  CHECK(ran.names() == std::vector<std::string>{"late", "last"});
}

TEST_CASE("OnDestroy::cancel cancels the queued tasks and the running one",
          "[providers][serial_queue]") {
  Ran ran;
  Gate gate;
  Posted<bool> held;
  Posted<std::string> queued;
  {
    SerialQueue queue{OnDestroy::cancel, test_thread};
    held = gate.hold(queue);
    queued = queue.post(Priority::normal, named(ran, "queued"));
  }
  CHECK(held.result.isFinished());
  CHECK(held.result.isCanceled());
  CHECK(not gate.released);
  CHECK(queued.result.isCanceled());
  CHECK(ran.names().empty());
}

TEST_CASE("a post from another thread during the join comes back cancelled",
          "[providers][serial_queue]") {
  Ran ran;
  Gate gate;
  std::atomic<bool> refused{false};
  QThreadPool posters;
  QFuture<void> poster;
  {
    SerialQueue queue{OnDestroy::drain, test_thread};
    const Posted<bool> held = gate.hold(queue);
    // Posts until the queue refuses (its destructor has begun), then lets
    // the running task, and so the join, finish.
    poster = QtConcurrent::run(&posters, [&queue, &ran, &refused, &gate] {
      while (not refused) {
        const Posted<std::string> p =
            queue.post(Priority::normal, named(ran, "posted"));
        refused = p.result.isFinished() and p.result.isCanceled();
        std::this_thread::yield();
      }
      gate.released = true;
    });
  }
  CHECK(refused);
  CHECK(gate.released);
  REQUIRE(mov::test::drive_until([&] { return poster.isFinished(); }, 30s));
}

TEST_CASE("a task that posts itself again lets the join finish",
          "[providers][serial_queue]") {
  auto runs = std::make_shared<std::atomic<int>>(0);
  {
    SerialQueue queue{OnDestroy::drain, test_thread};
    std::ignore =
        queue.post(Priority::normal, Repost{.queue = &queue, .runs = runs});
    REQUIRE(mov::test::drive_until([&] { return runs->load() > 3; }, 30s));
  }
  // Reached: once the destructor began, the repost was refused.
  CHECK(runs->load() > 3);
}

TEST_CASE("run_guarded: a task that throws finishes with on_throw's value",
          "[providers][guarded][serial_queue]") {
  const auto on_throw = [](Thrown t) noexcept {
    return t == Thrown::out_of_memory ? -1 : -2;
  };
  SECTION("on a SerialQueue") {
    SerialQueue queue{OnDestroy::drain, test_thread};
    Posted<int> oom = mov::providers::run_guarded(
        queue, Priority::normal,
        [](const StopToken&) -> int { throw std::bad_alloc{}; }, on_throw);
    Posted<int> other = mov::providers::run_guarded(
        queue, Priority::normal,
        [](const StopToken&) -> int { throw std::logic_error{"x"}; }, on_throw);
    Posted<int> fine = mov::providers::run_guarded(
        queue, Priority::normal, [](const StopToken&) { return 7; }, on_throw);
    await(fine.result);
    CHECK(take_finished(oom.result) == -1);
    CHECK(take_finished(other.result) == -2);
    CHECK(take_finished(fine.result) == 7);
  }
  SECTION("on a thread pool") {
    QFuture<int> f = mov::providers::run_guarded(
        *QThreadPool::globalInstance(), []() -> int { throw std::bad_alloc{}; },
        on_throw);
    await(f);
    CHECK(take_finished(f) == -1);
  }
}

namespace {

/// What the stress case's tasks record (Catch's checks are for the main
/// thread only: the tasks count, the test checks).
struct StressLog {
  std::atomic<int> in_flight{0};
  std::atomic<int> overlaps{0};
  std::mutex mutex;
  /// (poster, priority) -> the sequence numbers that ran, in run order.
  std::map<std::pair<int, int>, std::vector<int>> ran;
};

}  // namespace

TEST_CASE(
    "SerialQueue under posts, clears, cancels and stops from many threads",
    "[.][stress][providers][serial_queue]") {
  constexpr int posters_n = 4;
  constexpr int per_poster = 300;
  const std::uint32_t seed = std::random_device{}();
  INFO("seed " << seed);
  StressLog log;
  std::mutex posted_mutex;
  std::vector<Posted<int>> posted;
  std::atomic<int> posters_done{0};
  std::atomic<bool> chaos_done{false};
  QThreadPool threads;
  threads.setMaxThreadCount(posters_n + 1);
  std::vector<QFuture<void>> workers;
  {
    SerialQueue queue{OnDestroy::drain, test_thread};
    for (int p = 0; p < posters_n; ++p) {
      workers.push_back(QtConcurrent::run(&threads, [&, p] {
        std::mt19937 rng{seed + static_cast<std::uint32_t>(p)};
        std::array<int, 2> next{0, 0};
        for (int i = 0; i < per_poster; ++i) {
          const int prio = static_cast<int>(rng() % 2);
          const int seq = next.at(static_cast<std::size_t>(prio))++;
          Posted<int> one =
              queue.post(prio == 1 ? Priority::high : Priority::normal,
                         [&log, p, prio, seq](const StopToken&) noexcept {
                           if (log.in_flight.exchange(1) != 0) {
                             ++log.overlaps;
                           }
                           {
                             const std::scoped_lock lock{log.mutex};
                             log.ran[{p, prio}].push_back(seq);
                           }
                           log.in_flight.store(0);
                           return seq;
                         });
          const std::scoped_lock lock{posted_mutex};
          posted.push_back(std::move(one));
        }
        ++posters_done;
      }));
    }
    workers.push_back(QtConcurrent::run(&threads, [&] {
      std::mt19937 rng{seed ^ 0x9e3779b9U};
      while (posters_done.load() < posters_n) {
        switch (rng() % 8) {
          case 0:
            queue.clear();
            break;
          case 1:
            queue.cancel_all();
            break;
          default: {
            TaskStop stop;
            {
              const std::scoped_lock lock{posted_mutex};
              if (not posted.empty()) {
                stop = posted.at(rng() % posted.size()).stop;
              }
            }
            stop.cancel();
            break;
          }
        }
        std::this_thread::yield();
      }
      chaos_done = true;
    }));
    REQUIRE(mov::test::drive_until(
        [&] { return chaos_done.load() and posters_done.load() == posters_n; },
        60s));
    // The queue still runs what comes after. (How many of the others finish
    // before a cancel reaches them is up to the threads' timing: maybe none.)
    Posted<int> after = queue.post(Priority::normal,
                                   [](const StopToken&) noexcept { return 7; });
    await(after.result);
    CHECK(take_finished(after.result) == 7);
    REQUIRE(mov::test::drive_until(
        [&] {
          const std::scoped_lock lock{posted_mutex};
          return std::ranges::all_of(posted, [](const Posted<int>& p) {
            return p.result.isFinished();
          });
        },
        60s));
    // A stop that comes after a task finished changes nothing.
    for (const Posted<int>& p : posted) {
      p.stop.cancel();
    }
  }
  CHECK(log.overlaps.load() == 0);
  REQUIRE(posted.size() == std::size_t{posters_n * per_poster});
  // Each finished, with a value or cancelled, never both.
  for (const Posted<int>& p : posted) {
    CHECK(p.result.isFinished());
    CHECK(p.result.isCanceled() == (p.result.resultCount() == 0));
  }
  for (const auto& [key, seqs] : log.ran) {
    INFO("poster " << key.first << " priority " << key.second);
    CHECK(std::ranges::is_sorted(seqs));
  }
  REQUIRE(mov::test::drive_until(
      [&] {
        return std::ranges::all_of(
            workers, [](const QFuture<void>& w) { return w.isFinished(); });
      },
      30s));
}
