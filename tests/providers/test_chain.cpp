// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// How an owner holds and stops a fetch (docs/gui-design.md §3.4 rule 2,
// docs/providers-design.md §6.4): cancel_unfinished, the Qt behavior it
// relies on, and the [stress] cases for both chain shapes the app keeps (a
// fetch's job with a GUI-thread stage; a cache hit finished on the
// Network's thread), reselected at random points. The stress cases are
// hidden; ctest runs them as mov_providers_stress, and GP and G10b run that
// with `ctest --repeat until-fail:200`.

#include <QFuture>
#include <QLibraryInfo>
#include <QObject>
#include <QPromise>
#include <QString>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVersionNumber>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <random>
#include <utility>

#include "mov/core/provider/coops.hpp"
#include "mov/core/station.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"

namespace {

namespace cc = mov::core::coops;
namespace core = mov::core;
using namespace mov::providers;
using namespace mov::providers::test;

/// A ten-minute one-minute water level, `hour` hours after 2026-10-01.
cc::Request ten_minutes(unsigned hour) {
  const core::Time begin =
      at(2026, 10, 1, hour % 24) + std::chrono::days{hour / 24};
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

/// A finished future of 42 whose promise is gone.
QFuture<int> finished_42() {
  QPromise<int> promise;
  promise.start();
  promise.addResult(42);
  promise.finish();
  return promise.future();
}

/// Holds one fetch at a time as the app's SelectionFetch does
/// (gui-design.md §4.3): a generation, the kept chain (a GUI-thread stage
/// on the provider's future), and a reselection that cancels the chain
/// unless it finished, then starts the next fetch.
class Reselector final : public QObject {
 public:
  explicit Reselector(
      std::function<QFuture<Result<CoopsValue>>(unsigned)> start)
      : start_{std::move(start)} {}

  void reselect(unsigned which) {
    cancel_unfinished(pending_);
    const std::uint64_t gen = ++generation_;
    pending_ =
        start_(which).then(this, [this, gen](QFuture<Result<CoopsValue>> f) {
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
  std::function<QFuture<Result<CoopsValue>>(unsigned)> start_;
  QFuture<void> pending_;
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

TEST_CASE("cancel_unfinished cancels an unfinished chain and lets it go",
          "[providers][chain]") {
  QPromise<int> promise;
  promise.start();
  QObject context;
  bool ran = false;
  QFuture<void> chain =
      promise.future().then(&context, [&](int) { ran = true; });
  // A continuation that has not started is not isValid(): cancel_unfinished
  // must not take that for "nothing to cancel" (the CLI's first version did).
  REQUIRE(not chain.isValid());
  const QFuture<void> kept = chain;
  cancel_unfinished(chain);
  CHECK(promise.isCanceled());  // the cancel reached the head
  CHECK(kept.isCanceled());
  promise.addResult(1);
  promise.finish();
  CHECK(not ran);
}

TEST_CASE("cancel_unfinished leaves a finished chain and its head alone",
          "[providers][chain]") {
  QPromise<int> promise;
  promise.start();
  QObject context;
  bool ran = false;
  QFuture<void> chain =
      promise.future().then(&context, [&](int) { ran = true; });
  promise.addResult(1);
  promise.finish();  // the continuation runs here: same thread
  REQUIRE(chain.isFinished());
  cancel_unfinished(chain);
  CHECK(ran);
  CHECK(not promise.isCanceled());
  QFuture<void> none;
  cancel_unfinished(none);  // an empty future: nothing to do
  CHECK(not none.isValid());
}

TEST_CASE(
    "a continuation on this thread attached to a finished head runs "
    "inside then()",
    "[providers][chain]") {
  // What cancel_unfinished relies on under Qt 6.11.3 (QTBUG-151272): such a
  // continuation keeps a stale link to its head, and it is finished, so it
  // is never cancelled. Should Qt queue it instead, this fails and §6.4
  // needs another look.
  QObject context;
  bool ran = false;
  const QFuture<void> chain =
      finished_42().then(&context, [&](int v) { ran = v == 42; });
  CHECK(chain.isFinished());
  CHECK(ran);
}

TEST_CASE(
    "Qt fixed QTBUG-151272: cancelChain on a continuation of a "
    "finished, released head returns",
    "[providers][chain][qt]") {
  // Under Qt 6.11.3 cancelChain() here locks a mutex in the freed head and
  // hangs (docs/providers-design.md §6.4). The fix is in Qt 6.12; this case
  // runs from there on and fails (by ctest's timeout) if the bug is back.
  if (QLibraryInfo::version() < QVersionNumber{6, 12}) {
    SKIP(
        "QTBUG-151272 is not fixed before Qt 6.12; cancel_unfinished "
        "avoids it");
  }
  QObject context;
  QFuture<void> chain = finished_42().then(&context, [](int) {});
  REQUIRE(chain.isFinished());
  chain.cancelChain();
  CHECK(chain.isFinished());
}

TEST_CASE("a cache hit finishes on the Network's thread",
          "[providers][chain][cache]") {
  auto fake = fake_network(
      [](const HttpRequest& r) { return FakeResponse{.body = coops_body(r)}; });
  CoopsProvider provider{*fake.network};
  REQUIRE(finish(provider.fetch(ten_minutes(0))));
  QThread* finished_on = nullptr;
  // A continuation without a context runs on the thread that finishes its
  // head.
  const QFuture<bool> hit =
      provider.fetch(ten_minutes(0)).then([&](QFuture<Result<CoopsValue>> f) {
        finished_on = QThread::currentThread();
        return take_finished(f).has_value();
      });
  const auto r = finish(hit);
  REQUIRE(r);
  CHECK(*r);
  CHECK(finished_on == fake.network->thread());
  CHECK(fake.log->requests.size() == 1);
}

TEST_CASE("a cache hit cancelled before its copy arrives gets no result",
          "[providers][chain][cache]") {
  auto fake = fake_network(
      [](const HttpRequest& r) { return FakeResponse{.body = coops_body(r)}; });
  CoopsProvider provider{*fake.network};
  REQUIRE(finish(provider.fetch(ten_minutes(0))));
  QObject context;
  bool called = false;
  QFuture<Result<CoopsValue>> head = provider.fetch(ten_minutes(0));
  QFuture<void> chain = head.then(
      &context, [&](const QFuture<Result<CoopsValue>>&) { called = true; });
  // The copy is made on the pool and handed over through the event loop,
  // which has not run: the chain is unfinished unless the copy beat then().
  const bool was_unfinished = not chain.isFinished();
  cancel_unfinished(chain);
  REQUIRE(mov::test::drive_until([&] { return head.isFinished(); }, 30s));
  if (was_unfinished) {
    CHECK(head.isCanceled());
    CHECK(head.resultCount() == 0);
    CHECK(not called);
  } else {
    CHECK(called);
  }
}

TEST_CASE("a Network destroyed before a hit's copy arrives finishes the hit",
          "[providers][chain][cache]") {
  auto fake = fake_network(
      [](const HttpRequest& r) { return FakeResponse{.body = coops_body(r)}; });
  CoopsProvider provider{*fake.network};
  REQUIRE(finish(provider.fetch(ten_minutes(0))));
  QFuture<Result<CoopsValue>> head = provider.fetch(ten_minutes(0));
  fake.network.reset();
  // The hand-over was queued to the Network, which is gone: its promise is
  // cancelled and finished. (Unless the copy beat then(), which finished it
  // with the value at once.)
  REQUIRE(mov::test::drive_until([&] { return head.isFinished(); }, 30s));
  CHECK((head.isCanceled() or head.resultCount() == 1));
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
            .body = coops_body(r),
            .delay = std::chrono::milliseconds{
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
  auto fake = fake_network(
      [](const HttpRequest& r) { return FakeResponse{.body = coops_body(r)}; });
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
