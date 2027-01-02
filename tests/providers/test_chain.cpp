// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// How an owner keeps and stops a fetch (docs/gui-design.md §3.4 rule 2,
// docs/providers-design.md §6.4): keep() and KeptChain, the Qt behavior
// they rely on, cache hits (finished on the Network's thread, skipped when
// cancelled before their copy; the global pool parked so the order is
// fixed), and the [stress] cases for both chain shapes the app keeps (a
// fetch's job with a GUI-thread stage; a cache hit), reselected at random
// points. The stress cases are hidden; ctest runs them as
// mov_providers_stress, and GP and G10b run that with
// `ctest --repeat until-fail:200`.

#include <QFuture>
#include <QLibraryInfo>
#include <QObject>
#include <QPromise>
#include <QString>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVersionNumber>
#include <QtConcurrent/QtConcurrentRun>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <random>
#include <thread>
#include <utility>

#include "mov/core/provider/coops.hpp"
#include "mov/core/station.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/detail/job.hpp"
#include "mov/providers/detail/result_cache.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"

namespace {

namespace cc = mov::core::coops;
namespace core = mov::core;
using namespace mov::providers;
using namespace mov::test::providers;

/// A ten-minute one-minute water level, `hour` hours after 2026-10-01.
cc::Request ten_minutes(unsigned hour) {
  const core::Time begin = at(2026y / 10 / 1, std::chrono::hours{hour % 24}) +
                           std::chrono::days{hour / 24};
  return {.station = station<core::provider::Coops>("8729840"),
          .range = span(begin, begin + std::chrono::minutes{10}),
          .product = cc::WaterLevel{
              .kind = cc::ObservedLevel{.series = cc::Observed::one_minute},
              .datum = cc::Datum::msl}};
}

/// Three records from the request's begin_date.
QByteArray coops_body(const HttpRequest& r) {
  const QString begin = QUrlQuery{r.url}.queryItemValue(
      QStringLiteral("begin_date"), QUrl::FullyDecoded);
  const QString day = begin.left(4) + "-" + begin.mid(4, 2) + "-" +
                      begin.mid(6, 2) + begin.mid(8);
  QByteArray body = R"({"metadata":{"id":"8729840"},"data":[)";
  for (int i = 0; i < 3; ++i) {
    body += std::format(
                R"({}{{"t":"{}{}","v":"{}","s":"0","f":"0,0,0,0","q":"v"}})",
                i == 0 ? "" : ",", day.left(15).toStdString(), i, i)
                .c_str();
  }
  return body + "]}";
}

/// A Head of `future`, finishing on this thread (the providers make
/// them; these cases make their own to fix the order).
template <class T>
Head<T> head_of(QFuture<T> future) {
  return detail::HeadAccess::make(std::move(future), QThread::currentThread());
}

/// A finished future of 42 whose promise is gone.
QFuture<int> finished_42() {
  QPromise<int> promise;
  promise.start();
  promise.addResult(42);
  promise.finish();
  return promise.future();
}

/// The global pool held: its one thread runs a task that spins until
/// release(), so every pool task started meanwhile waits in its queue. The
/// order of a cache hit's copy and its consumer's cancel is then the test's.
class ParkedPool {
 public:
  ParkedPool()
      : pool_{*QThreadPool::globalInstance()}, was_{pool_.maxThreadCount()} {
    pool_.setMaxThreadCount(1);
    parked_ = QtConcurrent::run(&pool_, [this] {
      started_ = true;
      while (not released_) {
        std::this_thread::yield();
      }
    });
    REQUIRE(mov::test::drive_until([this] { return started_.load(); }, 30s));
  }
  ParkedPool(const ParkedPool&) = delete;
  ParkedPool& operator=(const ParkedPool&) = delete;
  ParkedPool(ParkedPool&&) = delete;
  ParkedPool& operator=(ParkedPool&&) = delete;
  ~ParkedPool() {
    released_ = true;
    pool_.setMaxThreadCount(was_);
  }

  /// Lets the pool go and waits until it has run everything queued.
  void release() {
    released_ = true;
    REQUIRE(mov::test::drive_until(
        [this] {
          return parked_.isFinished() and pool_.activeThreadCount() == 0;
        },
        30s));
  }

 private:
  QThreadPool& pool_;
  int was_;
  std::atomic<bool> started_{false};
  std::atomic<bool> released_{false};
  QFuture<void> parked_;
};

/// A cache hit of 7 through detail::from_cache, counting its copies.
struct Hits {
  std::shared_ptr<std::atomic<int>> copies =
      std::make_shared<std::atomic<int>>(0);

  [[nodiscard]] Head<Result<int>> hit(Network& network) const {
    return detail::from_cache<int, int>(
        network,
        detail::Hit<int>{.cached = {.value = std::make_shared<const int>(7),
                                    .trail = {},
                                    .asked = {}},
                         .term = {.settled = true}},
        [copies = copies](int v) {
          ++*copies;
          return v;
        });
  }
};

/// Holds one fetch at a time as the app's SelectionFetch does
/// (gui-design.md §4.3): a generation, the kept chain, and a reselection
/// that cancels it, then keeps the next fetch.
class Reselector final : public QObject {
 public:
  explicit Reselector(std::function<Head<Result<CoopsValue>>(unsigned)> start)
      : start_{std::move(start)} {}

  void reselect(unsigned which) {
    pending_.cancel();
    const std::uint64_t gen = ++generation_;
    pending_ =
        keep(start_(which), *this, [this, gen](QFuture<Result<CoopsValue>> f) {
          const auto result = take_finished(f);
          if (gen != generation_) {
            ++stale_;  // a cancelled chain must never get here
            return;
          }
          ++delivered_;
          delivered_generation_ = gen;
          if (not result) {
            ++failed_;
          }
        });
  }

  /// Whether the latest selection's result arrived.
  [[nodiscard]] bool current_delivered() const {
    return delivered_generation_ == generation_;
  }
  [[nodiscard]] std::size_t stale() const { return stale_; }
  [[nodiscard]] std::size_t delivered() const { return delivered_; }
  [[nodiscard]] std::size_t failed() const { return failed_; }

 private:
  std::function<Head<Result<CoopsValue>>(unsigned)> start_;
  KeptChain pending_;
  std::uint64_t generation_ = 0;
  std::uint64_t delivered_generation_ = 0;
  std::size_t stale_ = 0;
  std::size_t delivered_ = 0;
  std::size_t failed_ = 0;
};

/// Reselects `count` times at random moments (0 to 3 ms apart, some in
/// the same turn), then lets the last fetch finish.
void stress(Reselector& selector, unsigned choices, int count) {
  const auto seed = std::random_device{}();
  INFO("seed " << seed);
  std::mt19937 rng{seed};
  std::uniform_int_distribution<unsigned> which{0, choices - 1};
  std::uniform_int_distribution<int> delay_ms{0, 3};
  std::bernoulli_distribution twice{0.1};
  int remaining = count;
  QTimer timer;
  timer.setSingleShot(true);
  QObject::connect(&timer, &QTimer::timeout, [&] {
    selector.reselect(which(rng));
    if (twice(rng)) {
      selector.reselect(which(rng));  // two in one turn
    }
    if (--remaining > 0) {
      timer.start(std::chrono::milliseconds{delay_ms(rng)});
    }
  });
  timer.start(0);
  REQUIRE(mov::test::drive_until([&] { return remaining == 0; }, 60s));
  REQUIRE(mov::test::drive_until([&] { return selector.current_delivered(); },
                                 60s));
  mov::test::flush_deferred_deletes();
}

}  // namespace

TEST_CASE("KeptChain::cancel cancels an unfinished chain and lets it go",
          "[providers][chain]") {
  QPromise<int> promise;
  promise.start();
  QObject context;
  bool ran = false;
  KeptChain chain = keep(head_of(promise.future()), context,
                         [&](const QFuture<int>&) { ran = true; });
  chain.cancel();
  CHECK(promise.isCanceled());  // the cancel reached the head
  chain.cancel();               // holds nothing now
  promise.addResult(1);
  promise.finish();
  CHECK(not ran);
}

TEST_CASE("KeptChain::cancel leaves a finished chain and its head alone",
          "[providers][chain]") {
  QPromise<int> promise;
  promise.start();
  QObject context;
  bool ran = false;
  KeptChain chain = keep(head_of(promise.future()), context,
                         [&](const QFuture<int>&) { ran = true; });
  promise.addResult(1);
  promise.finish();  // the stage runs here: same thread
  REQUIRE(ran);
  chain.cancel();
  CHECK(not promise.isCanceled());
  KeptChain{}.cancel();  // a default chain holds nothing
  KeptChain moved = std::move(chain);
  moved.cancel();
}

TEST_CASE("a stage kept on a finished head runs inside keep()",
          "[providers][chain]") {
  // What KeptChain relies on under Qt 6.11.3 (QTBUG-151272): such a stage
  // keeps a stale link to its head, and it is finished, so it is never
  // cancelled. Should Qt queue it instead, this fails and §6.4 needs
  // another look.
  QObject context;
  bool ran = false;
  const KeptChain chain =
      keep(head_of(finished_42()), context,
           [&](QFuture<int> f) { ran = take_finished(f) == 42; });
  CHECK(ran);
}

TEST_CASE("a chain kept on a finished, released head cancels and returns",
          "[providers][chain]") {
  // The 6.11.3 hang, deterministic: the head finished and its promise is
  // gone before keep(); after keep() nothing holds the head, and the
  // stage's link to it dangles. cancel() must not walk it (a regression
  // shows as ctest's timeout).
  QObject context;
  KeptChain chain =
      keep(head_of(finished_42()), context, [](const QFuture<int>&) {});
  chain.cancel();
  SUCCEED("cancel returned");
}

TEST_CASE(
    "Qt fixed QTBUG-151272: cancelChain on a continuation of a "
    "finished, released head returns",
    "[providers][chain][qt]") {
  // Under Qt 6.11.3 cancelChain() here locks a mutex in the freed head and
  // hangs (docs/providers-design.md §6.4). The fix is in Qt 6.12; this case
  // runs from there on and fails (by ctest's timeout) if the bug is back.
  if (QLibraryInfo::version() < QVersionNumber{6, 12}) {
    SKIP("QTBUG-151272 is not fixed before Qt 6.12; KeptChain avoids it");
  }
  QObject context;
  QFuture<void> chain = finished_42().then(&context, [](int) {});
  REQUIRE(chain.isFinished());
  chain.cancelChain();
  CHECK(chain.isFinished());
}

TEST_CASE("a cache hit finishes on the Network's thread",
          "[providers][chain][cache]") {
  auto fake = fake_network([](const HttpRequest& r) {
    return FakeResponse{.what = FakeAnswer{.body = coops_body(r)}};
  });
  CoopsProvider provider{*fake.network};
  REQUIRE(finish(provider.fetch(ten_minutes(0))));
  QThread* finished_on = nullptr;
  // A continuation without a context runs on the thread that finishes its
  // head.
  const QFuture<bool> hit = raw(provider.fetch(ten_minutes(0)))
                                .then([&](QFuture<Result<CoopsValue>> f) {
                                  finished_on = QThread::currentThread();
                                  return take_finished(f).has_value();
                                });
  const auto r = finish(hit);
  REQUIRE(r);
  CHECK(*r);
  CHECK(finished_on == fake.network->thread());
  CHECK(fake.log->requests.size() == 1);
}

TEST_CASE("a cache hit reselected before its copies: only the last is copied",
          "[providers][chain][cache]") {
  auto fake = fake_network([](const HttpRequest&) { return FakeResponse{}; });
  const Hits hits;
  QObject context;
  int delivered = 0;
  ParkedPool parked;
  KeptChain pending;
  for (int i = 0; i < 50; ++i) {
    pending.cancel();
    pending =
        keep(hits.hit(*fake.network), context, [&](QFuture<Result<int>> f) {
          CHECK(take_finished(f).has_value());
          ++delivered;
        });
  }
  CHECK(hits.copies->load() == 0);
  parked.release();
  REQUIRE(mov::test::drive_until([&] { return delivered == 1; }, 30s));
  CHECK(hits.copies->load() == delivered);
}

TEST_CASE("a cache hit cancelled before its copy is not copied, gets no result",
          "[providers][chain][cache]") {
  auto fake = fake_network([](const HttpRequest&) { return FakeResponse{}; });
  const Hits hits;
  QObject context;
  bool called = false;
  ParkedPool parked;
  const QFuture<Result<int>> head = raw(hits.hit(*fake.network));
  KeptChain chain = keep(head_of(head), context,
                         [&](const QFuture<Result<int>>&) { called = true; });
  chain.cancel();
  CHECK(head.isCanceled());
  parked.release();
  // The hand-over finishes the promise on this thread, with no result.
  REQUIRE(mov::test::drive_until([&] { return head.isFinished(); }, 30s));
  CHECK(head.isCanceled());
  CHECK(head.resultCount() == 0);
  CHECK(hits.copies->load() == 0);
  CHECK(not called);
}

TEST_CASE(
    "a Network destroyed before a hit's copy cancels and finishes the hit",
    "[providers][chain][cache]") {
  auto fake = fake_network([](const HttpRequest&) { return FakeResponse{}; });
  const Hits hits;
  ParkedPool parked;
  const QFuture<Result<int>> head = raw(hits.hit(*fake.network));
  fake.network.reset();
  // The hand-over went with the Network (its context), on this thread, and
  // its promise with it: cancelled and finished, at once.
  CHECK(head.isFinished());
  CHECK(head.isCanceled());
  CHECK(head.resultCount() == 0);
  parked.release();
  CHECK(hits.copies->load() == 0);  // the copy saw it and was skipped
}

TEST_CASE(
    "a fetch's job with a GUI-thread stage, reselected at "
    "random points",
    "[.][stress][providers][chain]") {
  // No cache: every fetch is a job. Answers come 0 to 2 ms after the
  // request, so reselections land while an exchange is in flight, while
  // its parse or merge runs on the pool, and after the job finished.
  std::mt19937 delays{std::random_device{}()};
  auto fake = fake_network(
      [&](const HttpRequest& r) {
        return FakeResponse{
            .what = FakeAnswer{.body = coops_body(r)},
            .when = std::chrono::milliseconds{
                std::uniform_int_distribution<int>{0, 2}(delays)}};
      },
      NetworkOptions{.cache_bytes = 0});
  CoopsProvider provider{*fake.network};
  Reselector selector{
      [&](unsigned which) { return provider.fetch(ten_minutes(which)); }};
  stress(selector, 48, 400);
  CHECK(selector.stale() == 0);
  CHECK(selector.failed() == 0);
  CHECK(selector.delivered() >= 1);
  CHECK(Network::live_jobs() == 0);
  CHECK(fake.log->live == 0);
}

TEST_CASE(
    "a cache hit finished on the Network's thread, reselected "
    "at random points",
    "[.][stress][providers][chain][cache]") {
  auto fake = fake_network([](const HttpRequest& r) {
    return FakeResponse{.what = FakeAnswer{.body = coops_body(r)}};
  });
  CoopsProvider provider{*fake.network};
  constexpr unsigned cached = 8;
  for (unsigned i = 0; i < cached; ++i) {
    REQUIRE(finish(provider.fetch(ten_minutes(i))));
  }
  const std::size_t sent = fake.log->requests.size();
  Reselector selector{
      [&](unsigned which) { return provider.fetch(ten_minutes(which)); }};
  stress(selector, cached, 400);
  CHECK(selector.stale() == 0);
  CHECK(selector.failed() == 0);
  CHECK(fake.log->requests.size() == sent);  // every fetch was a hit
  CHECK(Network::live_jobs() == 0);
}
