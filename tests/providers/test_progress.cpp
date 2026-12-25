// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A fetch's progress, read-only (mov/providers/progress.hpp;
// docs/providers-design.md §6.4): every change a job reports reaches a
// watch, queued on its context, in order; nothing arrives once the watch or
// its context is gone; the view can neither cancel nor read the result.
// An owner keeps a head with keep(head, *this, g, on_progress), as the
// CLI's launch_more and SelectionFetch do: the last change always comes
// before g and nothing after it, even when the job finishes in the turn
// that reports its last change (a scripted head, and a fetch answered 404
// everywhere, show both orders).

#include <QFuture>
#include <QObject>
#include <QPromise>
#include <QString>
#include <QThread>
#include <QUrl>
#include <QUrlQuery>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/progress.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"

namespace {

namespace cc = mov::core::coops;
namespace core = mov::core;
using mov::fetch::Progress;
using namespace mov::providers;
using namespace mov::test::providers;

/// Ten days of one-minute water level: three requests of at most four days
/// (core::coops::max_window).
cc::Request ten_days() {
  const core::Time begin = at(2026y / 10 / 1);
  return {.station = station<core::provider::Coops>("8729840"),
          .range = span(begin, begin + std::chrono::days{10}),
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

/// Answers the `index`th request with its three records, once it is sent.
bool answer(const FakeNetwork& fake, std::size_t index) {
  if (not mov::test::drive_until(
          [&] { return fake.log->requests.size() > index; }, 30s)) {
    return false;
  }
  const HttpRequest& r = fake.log->requests[index];
  return fake.transport->complete(
      r.url.toString(QUrl::FullyEncoded),
      FakeResponse{.what = FakeAnswer{.body = coops_body(r)}});
}

/// Answers the `index`th request with a 404, once it is sent.
bool answer_404(const FakeNetwork& fake, std::size_t index) {
  if (not mov::test::drive_until(
          [&] { return fake.log->requests.size() > index; }, 30s)) {
    return false;
  }
  return fake.transport->complete(
      fake.log->requests[index].url.toString(QUrl::FullyEncoded),
      FakeResponse{.what = FakeAnswer{.status = 404, .body = "not here"}});
}

/// A lenient fetch whose every unit fails (404), answered one at a time:
/// the last unit ends the fetch (NoData) in the step that reports {3, 3}.
/// Returns once the third answer is given.
bool answer_all_404(const FakeNetwork& fake, std::vector<std::string>& order) {
  for (std::size_t i = 0; i < 2; ++i) {
    if (not answer_404(fake, i) or
        not mov::test::drive_until([&] { return order.size() == i + 2; },
                                   30s)) {
      return false;
    }
  }
  return answer_404(fake, 2);
}

FetchOptions lenient() {
  return FetchOptions{.strictness = mov::fetch::Strictness::lenient};
}

/// Whether `p` tells more than a turn at the request gate (Progress::queued),
/// which comes and goes with the host's spacing: the tests of the units and
/// bytes leave those changes out. `last` is the progress told before.
bool tells_units(std::optional<Progress>& last, Progress p) {
  const std::optional<Progress> before = std::exchange(last, p);
  if (not before) {
    return true;
  }
  CHECK(*before != p);  // never the same twice
  Progress units = *before;
  units.queued = p.queued;
  return units != p;
}

/// What a watch delivered of the units and bytes, and on which thread.
struct Seen {
  std::vector<Progress> changes;
  std::optional<Progress> last;
  bool off_thread = false;

  [[nodiscard]] auto recorder() {
    return [this](Progress p) {
      off_thread = off_thread or QThread::currentThread() != thread;
      if (tells_units(last, p)) {
        p.queued = false;
        changes.push_back(p);
      }
    };
  }
  QThread* thread = QThread::currentThread();
};

/// A head of the test's own: a promise and a progress feed on this
/// thread, which report and finish when the test says, as a job does
/// (publish, then finish in the same turn).
class ScriptedHead {
 public:
  ScriptedHead() {
    promise_.start();
    feed_->publish(Progress{.done = 0, .total = 2});
  }

  [[nodiscard]] Head<int> head() {
    return detail::HeadAccess::make(promise_.future(), QThread::currentThread(),
                                    feed_);
  }

  /// Two changes, then the result, in one turn: the stage (its context on
  /// this thread) runs inside finish(), before the changes' queued calls.
  void report_and_finish() {
    feed_->publish(Progress{.done = 1, .total = 2});
    feed_->publish(Progress{.done = 2, .total = 2});
    finish();
  }

  void finish() {
    promise_.addResult(1);
    promise_.finish();
  }

 private:
  QPromise<int> promise_;
  std::shared_ptr<detail::ProgressFeed> feed_ =
      std::make_shared<detail::ProgressFeed>();
};

/// A progress callback that appends `done` to `order` when the units change.
auto recorder_of(std::vector<std::string>& order) {
  return [&order, last = std::optional<Progress>{}](Progress p) mutable {
    if (tells_units(last, p)) {
      order.push_back(std::format("{}", p.done));
    }
  };
}

/// Runs the loop until the cancelled job has shut down and is deleted.
bool no_job_left() {
  return mov::test::drive_until([] { return Network::live_jobs() == 0; }, 30s);
}

// What a ProgressView offers: no cancel, no result, no future. (Named
// members, not calls: the no_blocking_calls gate reads any `.result(`.)
template <class V>
concept Cancels = requires { &V::cancel; };
template <class V>
concept HandsOutAFuture = requires { &V::future; };
template <class V>
concept HandsOutAResult = requires { &V::result; };
static_assert(Cancels<mov::providers::KeptChain>);  // the probe works
static_assert(not Cancels<ProgressView> and not Cancels<ProgressWatch>);
static_assert(not HandsOutAFuture<ProgressView>);
static_assert(not HandsOutAResult<ProgressView>);
static_assert(std::is_copy_constructible_v<ProgressView>);
static_assert(not std::is_copy_constructible_v<ProgressWatch>);

}  // namespace

TEST_CASE("a watch delivers each change of a fetch's progress, in order",
          "[providers][progress]") {
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; },
      NetworkOptions{.cache_bytes = 0});
  CoopsProvider provider{*fake.network};
  QObject context;
  Seen seen;
  std::optional<bool> ok;

  // A plain watch, then the head kept on the same context. (An owner uses
  // the progress overload of keep(): the cases below.)
  Head<Result<CoopsValue>> head = provider.fetch(ten_days());
  const ProgressView view = head.progress();
  // The fetch reported {0, 3} as it started, inside fetch().
  CHECK(view.latest() == Progress{.done = 0, .total = 3});
  const ProgressWatch watch = view.watch(context, seen.recorder());
  CHECK(watch.active());
  const KeptChain chain =
      keep(std::move(head), context, [&](QFuture<Result<CoopsValue>> f) {
        ok = take_finished(f).has_value();
      });

  // Queued: nothing is delivered before the loop runs.
  CHECK(seen.changes.empty());
  REQUIRE(
      mov::test::drive_until([&] { return seen.changes.size() == 1; }, 30s));
  CHECK(seen.changes.back() == Progress{.done = 0, .total = 3});

  // Each answer is one change, delivered before the next answer.
  for (std::size_t i = 0; i < 3; ++i) {
    REQUIRE(answer(fake, i));
    REQUIRE(mov::test::drive_until([&] { return seen.changes.size() == i + 2; },
                                   30s));
    CHECK(seen.changes.back() ==
          Progress{.done = static_cast<std::uint32_t>(i + 1), .total = 3});
  }
  REQUIRE(mov::test::drive_until([&] { return ok.has_value(); }, 30s));
  CHECK(ok == true);
  CHECK(view.latest() == Progress{.done = 3, .total = 3});
  CHECK(not seen.off_thread);
  mov::test::flush_deferred_deletes();
  CHECK(Network::live_jobs() == 0);
  // Nothing more comes once the fetch is over.
  REQUIRE(not mov::test::drive_until([&] { return seen.changes.size() > 4; },
                                     50ms));
}

TEST_CASE("a fetch behind another at the request gate tells that it waits",
          "[providers][progress][gate]") {
  // NDBC is asked one file at a time.
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; },
      NetworkOptions{.cache_bytes = 0});
  NdbcProvider provider{*fake.network};
  const auto request = [](std::string_view id) {
    return core::ndbc::StdMet{
        .station = station<core::provider::Ndbc>(id),
        .range = span(at(2020y / 1 / 1), at(2020y / 2 / 1))};
  };
  QObject context;
  const auto keep_it = [&context](auto head) {
    return keep(std::move(head), context, [](const auto&) {});
  };
  auto ahead = provider.fetch(request("41001"));
  auto behind = provider.fetch(request("41002"));
  const ProgressView ahead_view = ahead.progress();
  const ProgressView behind_view = behind.progress();
  KeptChain first = keep_it(std::move(ahead));
  KeptChain second = keep_it(std::move(behind));
  const auto queued = [](const ProgressView& view) {
    return view.latest().transform([](const Progress& p) { return p.queued; });
  };
  CHECK(queued(ahead_view) == false);
  CHECK(queued(behind_view) == true);
  CHECK(fake.log->requests.size() == 1);
  first.cancel();
  REQUIRE(mov::test::drive_until([&] { return fake.log->requests.size() == 2; },
                                 30s));
  CHECK(queued(behind_view) == false);
  second.cancel();
  CHECK(no_job_left());
}

TEST_CASE("a watch started late gets the latest progress first",
          "[providers][progress]") {
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; },
      NetworkOptions{.cache_bytes = 0});
  CoopsProvider provider{*fake.network};
  QObject context;
  Head<Result<CoopsValue>> head = provider.fetch(ten_days());
  const ProgressView view = head.progress();
  KeptChain chain =
      keep(std::move(head), context, [](const QFuture<Result<CoopsValue>>&) {});
  REQUIRE(answer(fake, 0));
  REQUIRE(mov::test::drive_until(
      [&] { return view.latest() == Progress{.done = 1, .total = 3}; }, 30s));

  Seen seen;
  const ProgressWatch watch = view.watch(context, seen.recorder());
  REQUIRE(
      mov::test::drive_until([&] { return not seen.changes.empty(); }, 30s));
  CHECK(seen.changes == std::vector{Progress{.done = 1, .total = 3}});
  chain.cancel();
  CHECK(no_job_left());
}

TEST_CASE("nothing is delivered once the watch is gone",
          "[providers][progress]") {
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; },
      NetworkOptions{.cache_bytes = 0});
  CoopsProvider provider{*fake.network};
  QObject context;
  Seen seen;
  Head<Result<CoopsValue>> head = provider.fetch(ten_days());
  ProgressWatch watch = head.progress().watch(context, seen.recorder());
  KeptChain chain =
      keep(std::move(head), context, [](const QFuture<Result<CoopsValue>>&) {});
  // The {0, 3} replay is queued; dropping the watch drops it too.
  watch = ProgressWatch{};
  CHECK(not watch.active());
  REQUIRE(answer(fake, 0));
  REQUIRE(not mov::test::drive_until([&] { return not seen.changes.empty(); },
                                     100ms));
  chain.cancel();
  CHECK(no_job_left());
}

TEST_CASE("nothing is delivered once the context is gone",
          "[providers][progress]") {
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; },
      NetworkOptions{.cache_bytes = 0});
  CoopsProvider provider{*fake.network};
  QObject chain_context;
  Seen seen;
  ProgressWatch watch;
  Head<Result<CoopsValue>> head = provider.fetch(ten_days());
  {
    QObject context;
    watch = head.progress().watch(context, seen.recorder());
  }  // the queued {0, 3} goes with the context
  KeptChain chain = keep(std::move(head), chain_context,
                         [](const QFuture<Result<CoopsValue>>&) {});
  REQUIRE(answer(fake, 0));
  REQUIRE(not mov::test::drive_until([&] { return not seen.changes.empty(); },
                                     100ms));
  CHECK(watch.active());  // the watch itself is harmless after its context
  chain.cancel();
  CHECK(no_job_left());
}

TEST_CASE("a cancelled fetch reports no more, and its watch outlives it",
          "[providers][progress]") {
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; },
      NetworkOptions{.cache_bytes = 0});
  CoopsProvider provider{*fake.network};
  QObject context;
  Seen seen;
  bool ran = false;
  Head<Result<CoopsValue>> head = provider.fetch(ten_days());
  const ProgressView view = head.progress();
  const ProgressWatch watch = view.watch(context, seen.recorder());
  KeptChain chain =
      keep(std::move(head), context,
           [&](const QFuture<Result<CoopsValue>>&) { ran = true; });
  REQUIRE(
      mov::test::drive_until([&] { return seen.changes.size() == 1; }, 30s));
  chain.cancel();  // the view did not stop the fetch: the chain does
  CHECK(no_job_left());
  CHECK(fake.transport->hanging() == 0);
  REQUIRE(not mov::test::drive_until([&] { return seen.changes.size() > 1; },
                                     100ms));
  CHECK(not ran);
  CHECK(view.latest() == Progress{.done = 0, .total = 3});
}

TEST_CASE("a callback may destroy its own watch", "[providers][progress]") {
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; },
      NetworkOptions{.cache_bytes = 0});
  CoopsProvider provider{*fake.network};
  QObject context;
  int calls = 0;
  ProgressWatch watch;
  Head<Result<CoopsValue>> head = provider.fetch(ten_days());
  watch = head.progress().watch(context, [&](Progress) {
    ++calls;
    watch = ProgressWatch{};
  });
  KeptChain chain =
      keep(std::move(head), context, [](const QFuture<Result<CoopsValue>>&) {});
  REQUIRE(mov::test::drive_until([&] { return calls == 1; }, 30s));
  REQUIRE(answer(fake, 0));
  REQUIRE(not mov::test::drive_until([&] { return calls > 1; }, 100ms));
  CHECK(not watch.active());
  chain.cancel();
  CHECK(no_job_left());
}

TEST_CASE(
    "a plain watch hears the last change after the kept stage when "
    "the job finishes in that turn",
    "[providers][progress]") {
  // A job can finish in the turn that reports its last change: when its
  // merge is done before the continuation is attached, the merged event
  // is handled in the same drain. The stage then runs inside finish(),
  // before the change's queued call. The head below does the same,
  // deterministically.
  ScriptedHead scripted;
  QObject context;
  std::vector<std::string> order;
  Head<int> head = scripted.head();
  const ProgressWatch watch =
      head.progress().watch(context, recorder_of(order));
  const KeptChain chain =
      keep(std::move(head), context,
           [&](const QFuture<int>&) { order.emplace_back("stage"); });
  REQUIRE(mov::test::drive_until([&] { return order.size() == 1; }, 30s));
  scripted.report_and_finish();
  CHECK(order == std::vector<std::string>{"0", "stage"});
  REQUIRE(mov::test::drive_until([&] { return order.size() == 4; }, 30s));
  CHECK(order == std::vector<std::string>{"0", "stage", "1", "2"});
}

TEST_CASE(
    "keep with a progress callback: the last change before the result, "
    "in the same turn",
    "[providers][progress][regression]") {
  // The flake of a loaded run: the stage ran before the last change's
  // queued call, and dropped it. The stage now hands on the latest
  // progress first; the change between is skipped, never the last.
  ScriptedHead scripted;
  QObject context;
  std::vector<std::string> order;
  const KeptChain chain = keep(
      scripted.head(), context,
      [&](const QFuture<int>&) { order.emplace_back("stage"); },
      recorder_of(order));
  REQUIRE(mov::test::drive_until([&] { return order.size() == 1; }, 30s));
  scripted.report_and_finish();
  CHECK(order == std::vector<std::string>{"0", "2", "stage"});
  REQUIRE(not mov::test::drive_until([&] { return order.size() > 3; }, 100ms));
}

TEST_CASE(
    "keep with a progress callback: a last change already heard is "
    "not told again",
    "[providers][progress]") {
  ScriptedHead scripted;
  QObject context;
  std::vector<std::string> order;
  const KeptChain chain = keep(
      scripted.head(), context,
      [&](const QFuture<int>&) { order.emplace_back("stage"); },
      recorder_of(order));
  REQUIRE(mov::test::drive_until([&] { return order.size() == 1; }, 30s));
  scripted.finish();
  CHECK(order == std::vector<std::string>{"0", "stage"});
  REQUIRE(not mov::test::drive_until([&] { return order.size() > 2; }, 100ms));
}

TEST_CASE(
    "keep with a progress callback: the last change may cancel the "
    "chain, and the stage stops",
    "[providers][progress][regression]") {
  ScriptedHead scripted;
  QObject context;
  std::vector<std::string> order;
  KeptChain chain;
  chain = keep(
      scripted.head(), context,
      [&](const QFuture<int>&) { order.emplace_back("stage"); },
      [&](Progress p) {
        order.push_back(std::format("{}", p.done));
        if (p.done == 2) {
          chain.cancel();  // inside the stage: the told last change
        }
      });
  REQUIRE(mov::test::drive_until([&] { return order.size() == 1; }, 30s));
  scripted.report_and_finish();
  CHECK(order == std::vector<std::string>{"0", "2"});
  REQUIRE(not mov::test::drive_until([&] { return order.size() > 2; }, 100ms));
}

TEST_CASE(
    "keep with a progress callback: the last change may destroy the "
    "context, and the stage stops",
    "[providers][progress][regression]") {
  ScriptedHead scripted;
  auto context = std::make_unique<QObject>();
  std::vector<std::string> order;
  const KeptChain chain = keep(
      scripted.head(), *context,
      [&](const QFuture<int>&) { order.emplace_back("stage"); },
      [&](Progress p) {
        order.push_back(std::format("{}", p.done));
        if (p.done == 2) {
          context.reset();
        }
      });
  REQUIRE(mov::test::drive_until([&] { return order.size() == 1; }, 30s));
  scripted.report_and_finish();
  CHECK(order == std::vector<std::string>{"0", "2"});
  CHECK(context == nullptr);
  REQUIRE(not mov::test::drive_until([&] { return order.size() > 2; }, 100ms));
}

TEST_CASE(
    "keep with a progress callback on a head that has finished: the "
    "latest progress, then the stage, inside keep()",
    "[providers][progress]") {
  ScriptedHead scripted;
  scripted.report_and_finish();
  QObject context;
  std::vector<std::string> order;
  const KeptChain chain = keep(
      scripted.head(), context,
      [&](const QFuture<int>&) { order.emplace_back("stage"); },
      recorder_of(order));
  CHECK(order == std::vector<std::string>{"2", "stage"});
  REQUIRE(not mov::test::drive_until([&] { return order.size() > 2; }, 100ms));
}

TEST_CASE(
    "a fetch whose last unit ends it in failure finishes in the turn "
    "of its last change: a plain watch hears it after the stage",
    "[providers][progress]") {
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; },
      NetworkOptions{.cache_bytes = 0});
  CoopsProvider provider{*fake.network};
  QObject context;
  std::vector<std::string> order;
  Head<Result<CoopsValue>> head = provider.fetch(ten_days(), lenient());
  const ProgressWatch watch =
      head.progress().watch(context, recorder_of(order));
  const KeptChain chain = keep(
      std::move(head), context,
      [&](const QFuture<Result<CoopsValue>>&) { order.emplace_back("stage"); });
  REQUIRE(answer_all_404(fake, order));
  REQUIRE(mov::test::drive_until([&] { return order.size() == 5; }, 30s));
  CHECK(order == std::vector<std::string>{"0", "1", "2", "stage", "3"});
}

TEST_CASE(
    "keep with a progress callback: a fetch whose last unit ends it "
    "in failure still tells its last change first",
    "[providers][progress][regression]") {
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; },
      NetworkOptions{.cache_bytes = 0});
  CoopsProvider provider{*fake.network};
  QObject context;
  std::vector<std::string> order;
  std::optional<bool> ok;
  const KeptChain chain = keep(
      provider.fetch(ten_days(), lenient()), context,
      [&](QFuture<Result<CoopsValue>> f) {
        ok = take_finished(f).has_value();
        order.emplace_back("stage");
      },
      recorder_of(order));
  REQUIRE(answer_all_404(fake, order));
  REQUIRE(mov::test::drive_until([&] { return order.size() == 5; }, 30s));
  CHECK(order == std::vector<std::string>{"0", "1", "2", "3", "stage"});
  CHECK(ok == false);
  REQUIRE(not mov::test::drive_until([&] { return order.size() > 5; }, 100ms));
}

TEST_CASE("keep with a progress callback on a cache hit: the stage alone",
          "[providers][progress]") {
  auto fake = fake_network([](const HttpRequest& r) {
    return FakeResponse{.what = FakeAnswer{.body = coops_body(r)}};
  });
  CoopsProvider provider{*fake.network};
  const cc::Request request{
      .station = station<core::provider::Coops>("8729840"),
      .range = span(at(2026y / 10 / 1), at(2026y / 10 / 1, 10min)),
      .product = cc::WaterLevel{
          .kind = cc::ObservedLevel{.series = cc::Observed::one_minute},
          .datum = cc::Datum::msl}};
  REQUIRE(finish(provider.fetch(request)));
  QObject context;
  std::vector<std::string> order;
  const KeptChain chain = keep(
      provider.fetch(request), context,
      [&](const QFuture<Result<CoopsValue>>&) { order.emplace_back("stage"); },
      recorder_of(order));
  REQUIRE(mov::test::drive_until([&] { return not order.empty(); }, 30s));
  REQUIRE(not mov::test::drive_until([&] { return order.size() > 1; }, 100ms));
  CHECK(order == std::vector<std::string>{"stage"});
  CHECK(fake.log->requests.size() == 1);
}

TEST_CASE("keep with a progress callback: every change, then the result",
          "[providers][progress]") {
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; },
      NetworkOptions{.cache_bytes = 0});
  CoopsProvider provider{*fake.network};
  QObject context;
  std::vector<std::string> order;
  const KeptChain chain = keep(
      provider.fetch(ten_days()), context,
      [&](const QFuture<Result<CoopsValue>>&) { order.emplace_back("stage"); },
      recorder_of(order));
  for (std::size_t i = 0; i < 2; ++i) {
    REQUIRE(answer(fake, i));
    REQUIRE(mov::test::drive_until([&] { return order.size() == i + 2; }, 30s));
  }
  REQUIRE(answer(fake, 2));
  REQUIRE(mov::test::drive_until([&] { return order.size() == 5; }, 30s));
  REQUIRE(not mov::test::drive_until([&] { return order.size() > 5; }, 100ms));
  CHECK(order == std::vector<std::string>{"0", "1", "2", "3", "stage"});
}

TEST_CASE("keep with a progress callback: nothing after cancel()",
          "[providers][progress]") {
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; },
      NetworkOptions{.cache_bytes = 0});
  CoopsProvider provider{*fake.network};
  QObject context;
  int calls = 0;
  bool ran = false;
  KeptChain chain = keep(
      provider.fetch(ten_days()), context,
      [&](const QFuture<Result<CoopsValue>>&) { ran = true; },
      [&](Progress) { ++calls; });
  // The {0, 3} replay is queued; the cancel drops it.
  chain.cancel();
  CHECK(no_job_left());
  REQUIRE(not mov::test::drive_until([&] { return calls > 0 or ran; }, 100ms));
}

TEST_CASE("a head without progress of its own reports nothing",
          "[providers][progress]") {
  QPromise<int> promise;
  promise.start();
  const Head<int> head =
      detail::HeadAccess::make(promise.future(), QThread::currentThread());
  QObject context;
  bool called = false;
  const ProgressView view = head.progress();
  CHECK(not view.latest());
  const ProgressWatch watch =
      view.watch(context, [&](Progress) { called = true; });
  CHECK(not watch.active());
  promise.finish();
  REQUIRE(not mov::test::drive_until([&] { return called; }, 50ms));
  CHECK(not ProgressView{}.latest());
}

TEST_CASE("a cache hit's head reports nothing", "[providers][progress]") {
  auto fake = fake_network([](const HttpRequest& r) {
    return FakeResponse{.what = FakeAnswer{.body = coops_body(r)}};
  });
  CoopsProvider provider{*fake.network};
  const cc::Request request{
      .station = station<core::provider::Coops>("8729840"),
      .range = span(at(2026y / 10 / 1), at(2026y / 10 / 1, 10min)),
      .product = cc::WaterLevel{
          .kind = cc::ObservedLevel{.series = cc::Observed::one_minute},
          .datum = cc::Datum::msl}};
  REQUIRE(finish(provider.fetch(request)));
  Head<Result<CoopsValue>> hit = provider.fetch(request);
  CHECK(not hit.progress().latest());
  const auto served = finish(std::move(hit));
  REQUIRE(served);
  CHECK(fake.log->requests.size() == 1);
}

TEST_CASE("the body bytes a fetch receives reach its progress, every 64 KiB",
          "[providers][progress]") {
  // A watchdog restarts on any change (app::CatalogRefresher's stall): a
  // long download must show activity before its request is done.
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; },
      NetworkOptions{.cache_bytes = 0});
  CoopsProvider provider{*fake.network};
  QObject context;
  Seen seen;
  const Head<Result<CoopsValue>> head = provider.fetch(ten_days());
  const ProgressView view = head.progress();
  const ProgressWatch watch = view.watch(context, seen.recorder());
  REQUIRE(mov::test::drive_until([&] { return not fake.log->requests.empty(); },
                                 30s));
  const QString first =
      fake.log->requests.front().url.toString(QUrl::FullyEncoded);

  // Under a step: nothing new.
  REQUIRE(fake.transport->receive(first, 40'000));
  CHECK(not mov::test::drive_until([] { return false; }, 50ms));
  CHECK(view.latest() == Progress{.done = 0, .total = 3});
  // Past 65,536 bytes: published, with the units as they were.
  REQUIRE(fake.transport->receive(first, 40'000));
  REQUIRE(mov::test::drive_until(
      [&] {
        return view.latest() ==
               Progress{.done = 0, .total = 3, .received_bytes = 80'000};
      },
      30s));
  // The units' next change carries the bytes along.
  REQUIRE(fake.transport->complete(
      first,
      FakeResponse{
          .what = FakeAnswer{.body = coops_body(fake.log->requests.front())}}));
  REQUIRE(mov::test::drive_until(
      [&] {
        return seen.changes.size() >= 3 and
               seen.changes.back() ==
                   Progress{.done = 1, .total = 3, .received_bytes = 80'000};
      },
      30s));
  CHECK(seen.changes == std::vector<Progress>{
                            {.done = 0, .total = 3},
                            {.done = 0, .total = 3, .received_bytes = 80'000},
                            {.done = 1, .total = 3, .received_bytes = 80'000}});
  CHECK(not seen.off_thread);
  // A completed exchange reports nothing more.
  CHECK(not fake.transport->receive(first, 1'000'000));
  fake.network.reset();
  mov::test::flush_deferred_deletes();
  CHECK(Network::live_jobs() == 0);
}
