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
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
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
#include "mov/fetch/error.hpp"
#include "mov/fetch/origin.hpp"
#include "mov/fetch/progress.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/progress.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"

namespace {

namespace cc = mov::core::coops;
namespace core = mov::core;
using mov::fetch::Activity;
using mov::fetch::Progress;
using mov::fetch::Units;
using namespace mov::providers;
using namespace mov::test::providers;

FakeResponse hang(const HttpRequest& /*r*/) {
  return FakeResponse{.when = Hang{}};
}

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

/// Whether `p` tells other units than `last`, the progress told before: its
/// activity comes and goes with the host's spacing, and signs of life are
/// tests of their own.
bool tells_units(std::optional<Progress>& last, const Progress& p) {
  const std::optional<Progress> before = std::exchange(last, p);
  if (not before) {
    return true;
  }
  CHECK(*before != p);  // never the same twice
  CHECK(p.signs >= before->signs);
  return before->units != p.units;
}

/// The units of the latest progress.
std::optional<Units> units_of(const ProgressView& view) {
  return view.latest().transform([](const Progress& p) { return p.units; });
}

/// What a watch delivered of the units, and on which thread.
struct Seen {
  std::vector<Units> changes;
  std::optional<Progress> last;
  bool off_thread = false;

  [[nodiscard]] auto recorder() {
    return [this](const Progress& p) {
      off_thread = off_thread or QThread::currentThread() != thread;
      if (tells_units(last, p)) {
        changes.push_back(p.units);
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
    feed_->publish(Progress{.units = {.done = 0, .total = 2}});
  }

  [[nodiscard]] Head<int> head() {
    return detail::HeadAccess::make(promise_.future(), QThread::currentThread(),
                                    feed_);
  }

  /// Two changes, then the result, in one turn: the stage (its context on
  /// this thread) runs inside finish(), before the changes' queued calls.
  void report_and_finish() {
    feed_->publish(Progress{.units = {.done = 1, .total = 2}});
    feed_->publish(Progress{.units = {.done = 2, .total = 2}});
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
      order.push_back(std::format("{}", p.units.done));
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
  CHECK(units_of(view) == Units{.done = 0, .total = 3});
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
  CHECK(seen.changes.back() == Units{.done = 0, .total = 3});

  // Each answer is one change, delivered before the next answer.
  for (std::size_t i = 0; i < 3; ++i) {
    REQUIRE(answer(fake, i));
    REQUIRE(mov::test::drive_until([&] { return seen.changes.size() == i + 2; },
                                   30s));
    CHECK(seen.changes.back() ==
          Units{.done = static_cast<std::uint32_t>(i + 1), .total = 3});
  }
  REQUIRE(mov::test::drive_until([&] { return ok.has_value(); }, 30s));
  CHECK(ok == true);
  CHECK(units_of(view) == Units{.done = 3, .total = 3});
  CHECK(not seen.off_thread);
  mov::test::flush_deferred_deletes();
  CHECK(Network::live_jobs() == 0);
  // Nothing more comes once the fetch is over.
  REQUIRE(not mov::test::drive_until([&] { return seen.changes.size() > 4; },
                                     50ms));
}

namespace {

/// NDBC's fetches over a transport the test answers, NDBC taking one request
/// at a time; each kept until the test ends.
struct GateRig {
  explicit GateRig(FakeTransport::Script script = hang,
                   NetworkOptions options = {.cache_bytes = 0})
      : fake{fake_network(std::move(script), std::move(options))} {}

  /// Fetches buoy `id`'s January 2020, one file.
  ProgressView add(std::string_view id) {
    auto head = provider.fetch(core::ndbc::StdMet{
        .station = station<core::provider::Ndbc>(id),
        .range = span(at(2020y / 1 / 1), at(2020y / 2 / 1))});
    ProgressView view = head.progress();
    kept.push_back(keep(std::move(head), context, [](const auto&) {}));
    return view;
  }
  [[nodiscard]] static bool reaches(const ProgressView& view, Activity a) {
    return mov::test::drive_until([&] { return activity_of(view) == a; }, 30s);
  }
  [[nodiscard]] static std::optional<Activity> activity_of(
      const ProgressView& view) {
    return view.latest().transform(
        [](const Progress& p) { return p.activity; });
  }
  [[nodiscard]] static std::uint64_t signs_of(const ProgressView& view) {
    return view.latest().value_or(Progress{}).signs;
  }

  FakeNetwork fake;
  NdbcProvider provider{*fake.network};
  QObject context;
  std::vector<KeptChain> kept;
};

}  // namespace

TEST_CASE("the activities of a fetch combine to the most hopeful",
          "[providers][progress]") {
  using enum Activity;
  using mov::fetch::combine;
  constexpr std::array all{none, held, waiting, active};
  for (const Activity a : all) {
    CHECK(combine(a, none) == a);
    CHECK(combine(none, a) == a);
    CHECK(combine(a, a) == a);
    for (const Activity b : all) {
      CHECK(combine(a, b) == combine(b, a));
      for (const Activity c : all) {
        CHECK(combine(combine(a, b), c) == combine(a, combine(b, c)));
      }
    }
  }
  CHECK(combine(held, waiting) == waiting);
  CHECK(combine(waiting, active) == active);
}

TEST_CASE("a fetch behind another at the request gate waits",
          "[providers][progress][gate]") {
  GateRig rig;
  const ProgressView ahead = rig.add("41001");
  const ProgressView behind = rig.add("41002");
  // Alone at the host: let through, and never told that it waits.
  CHECK(GateRig::activity_of(ahead) == Activity::active);
  CHECK(GateRig::activity_of(behind) == Activity::waiting);
  CHECK(rig.fake.log->requests.size() == 1);
  rig.kept.front().cancel();
  CHECK(GateRig::reaches(behind, Activity::active));
  CHECK(GateRig::signs_of(behind) == 0);  // to be let through is no sign
}

TEST_CASE("one request under way and others at the gate: active",
          "[providers][progress][gate]") {
  // Three requests of one fetch; CO-OPS takes two.
  auto fake = fake_network(hang, NetworkOptions{.cache_bytes = 0});
  CoopsProvider provider{*fake.network};
  QObject context;
  auto head = provider.fetch(ten_days());
  const ProgressView view = head.progress();
  std::vector<Activity> seen;
  KeptChain chain = keep(
      std::move(head), context, [](const auto&) {},
      [&](const Progress& p) { seen.push_back(p.activity); });
  REQUIRE(mov::test::drive_until([&] { return fake.log->requests.size() == 2; },
                                 30s));
  CHECK_FALSE(mov::test::drive_until([] { return false; }, 50ms));
  CHECK(std::ranges::all_of(seen,
                            [](Activity a) { return a == Activity::active; }));
  chain.cancel();
}

TEST_CASE("a pause of its own is active, one the server asked for is held",
          "[providers][progress][gate]") {
  const bool server_asked = GENERATE(false, true);
  CAPTURE(server_asked);
  // Backoff may be drawn short; a pause that lasts is needed here.
  GateRig rig{[server_asked](const HttpRequest&) {
                FakeAnswer refusal{.status = 503, .body = "busy"};
                if (server_asked) {
                  refusal.status = 429;
                  refusal.retry_after = "60";
                }
                return FakeResponse{.what = refusal};
              },
              NetworkOptions{.retry = *mov::fetch::RetryPolicy::make(
                                 {.base = std::chrono::minutes{30},
                                  .cap = std::chrono::hours{1}}),
                             .cache_bytes = 0}};
  const ProgressView refused = rig.add("41001");
  const ProgressView behind = rig.add("41002");
  REQUIRE(mov::test::drive_until([&] { return GateRig::signs_of(refused) > 0; },
                                 30s));
  if (server_asked) {
    CHECK(GateRig::reaches(refused, Activity::held));
    CHECK(GateRig::reaches(behind, Activity::held));
    CHECK(rig.fake.log->requests.size() == 1);
  } else {
    // Its own backoff, which its clock counts; a refusal is an answer.
    CHECK(not mov::test::drive_until(
        [&] { return GateRig::activity_of(refused) != Activity::active; },
        100ms));
    CHECK(GateRig::activity_of(refused) == Activity::active);
  }
}

TEST_CASE("an answer to be parsed keeps a fetch active",
          "[providers][progress]") {
  mov::test::GlobalPool pool{1};
  pool.hold(1);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 30s));
  auto fake = fake_network(hang, NetworkOptions{.cache_bytes = 0});
  CoopsProvider provider{*fake.network};
  QObject context;
  bool ended = false;
  auto head = provider.fetch(ten_days());
  const ProgressView view = head.progress();
  std::vector<Activity> seen;
  const KeptChain chain = keep(
      std::move(head), context, [&](const auto&) { ended = true; },
      [&](const Progress& p) { seen.push_back(p.activity); });
  for (std::size_t i = 0; i < 3; ++i) {
    REQUIRE(mov::test::drive_until(
        [&] { return fake.log->requests.size() > i; }, 30s));
    REQUIRE(answer(fake, i));
  }
  // Every answer is here and nothing is parsed: no exchange is left.
  REQUIRE(mov::test::drive_until(
      [&] { return fake.log->live == 0 and GateRig::signs_of(view) >= 3; },
      30s));
  CHECK_FALSE(mov::test::drive_until([] { return false; }, 50ms));
  CHECK(GateRig::activity_of(view) == Activity::active);
  pool.release();
  REQUIRE(mov::test::drive_until([&] { return ended; }, 30s));
  // Nothing is left to do once the result is here, and not before.
  REQUIRE_FALSE(seen.empty());
  CHECK(seen.back() == Activity::none);
  seen.pop_back();
  CHECK(std::ranges::all_of(seen,
                            [](Activity a) { return a == Activity::active; }));
}

TEST_CASE("signs of life: a fetch's own, and its host's while it waits",
          "[providers][progress][gate]") {
  GateRig rig;
  const ProgressView ahead = rig.add("41001");
  const ProgressView behind = rig.add("41002");
  auto coops = CoopsProvider{*rig.fake.network}.fetch(ten_days());
  const ProgressView elsewhere = coops.progress();
  rig.kept.push_back(keep(std::move(coops), rig.context, [](const auto&) {}));
  const QString first = QStringLiteral("41001");
  const auto signs = [&](const ProgressView& view, std::uint64_t n) {
    return mov::test::drive_until([&] { return GateRig::signs_of(view) == n; },
                                  30s);
  };
  const auto quiet = [] {
    return not mov::test::drive_until([] { return false; }, 50ms);
  };
  REQUIRE(mov::test::drive_until(
      [&] { return rig.fake.log->requests.size() >= 2; }, 30s));

  // Any byte is a sign to the fetch that reads it; to its neighbors only a
  // full 64 KiB is: a host whose answers begin and never end must not keep
  // them waiting.
  REQUIRE(rig.fake.transport->receive(first, 1));
  CHECK(signs(ahead, 1));
  REQUIRE(rig.fake.transport->receive(first, 40'000));
  CHECK(quiet());
  CHECK(GateRig::signs_of(behind) == 0);
  REQUIRE(rig.fake.transport->receive(first, 40'000));
  CHECK(signs(behind, 1));
  const std::uint64_t own = GateRig::signs_of(ahead);

  SECTION("an answer, whatever it says") {
    REQUIRE(rig.fake.transport->complete(
        first,
        FakeResponse{.what = FakeAnswer{.status = 404, .body = "none"}}));
    CHECK(signs(behind, 2));
    CHECK(GateRig::signs_of(ahead) > own);
  }
  SECTION("a timeout is none") {
    REQUIRE(rig.fake.transport->complete(
        first,
        FakeResponse{.what = mov::fetch::TransportErrc::inactivity_timeout}));
    CHECK(quiet());
    CHECK(GateRig::signs_of(ahead) == own);
    CHECK(GateRig::signs_of(behind) == 1);
  }
  // Another host's life says nothing of this one, nor this one's of it.
  CHECK(GateRig::signs_of(elsewhere) == 0);
}

TEST_CASE("a slow body is alive at every byte, told once a second",
          "[providers][progress][regression]") {
  // Bryce M2: a body may pass the throughput floor and still end no 64 KiB
  // for longer than a stall.
  GateRig rig;
  const ProgressView slow = rig.add("41001");
  const QString url = QStringLiteral("41001");
  REQUIRE(mov::test::drive_until(
      [&] { return not rig.fake.log->requests.empty(); }, 30s));
  const auto begin = std::chrono::steady_clock::now();
  std::uint64_t bytes = 0;
  REQUIRE(mov::test::drive_until(
      [&] {
        bytes += rig.fake.transport->receive(url, 1) ? 1U : 0U;
        return GateRig::signs_of(slow) == 2;
      },
      30s));
  CHECK(std::chrono::steady_clock::now() - begin >= 1s);
  CHECK(bytes > 2);
  CHECK(bytes < 65'536);
}

TEST_CASE("a pause too long to wait for ends everyone behind it at once",
          "[providers][progress][gate][regression]") {
  // Bryce S1. One second more than the retry policy accepts.
  GateRig rig{[](const HttpRequest& r) {
    if (r.origin == mov::fetch::Origin::coops_data) {
      return FakeResponse{.when = Hang{}};
    }
    return FakeResponse{.what = FakeAnswer{.status = 429,
                                           .body = "slow down",
                                           .retry_after = "121"}};
  }};
  std::map<std::string, std::optional<mov::fetch::Failure>> ended;
  const auto fetch = [&](const std::string& id,
                         const FetchOptions& options = {}) {
    rig.kept.push_back(
        keep(rig.provider.fetch(
                 core::ndbc::StdMet{
                     .station = station<core::provider::Ndbc>(id),
                     .range = span(at(2019y / 1 / 1), at(2020y / 2 / 1))},
                 options),
             rig.context, [&ended, id](QFuture<Result<NdbcValue>> f) {
               auto result = take_finished(f);
               ended[id] = result ? std::nullopt
                                  : std::optional{std::move(result).error()};
             }));
  };
  auto coops = CoopsProvider{*rig.fake.network}.fetch(ten_days());
  bool coops_ended = false;
  rig.kept.push_back(keep(std::move(coops), rig.context,
                          [&](const auto&) { coops_ended = true; }));
  const auto rate_limited = [&](const std::string& id) {
    const mov::fetch::Failure failure = mov::test::must(ended.at(id));
    const auto* limit = std::get_if<mov::fetch::RateLimited>(&failure.error);
    REQUIRE(limit != nullptr);
    CHECK(limit->origin == mov::fetch::Origin::ndbc);
    // What is left of the pause.
    CHECK(limit->retry_after > 60s);
    CHECK(limit->retry_after <= 121s);
  };
  fetch("41001");
  fetch("41002");
  // Lenient too: none of its units can be had.
  fetch("41003", lenient());
  REQUIRE(mov::test::drive_until([&] { return ended.size() == 3; }, 30s));
  rate_limited("41001");
  rate_limited("41002");
  rate_limited("41003");
  // Asked while the pause goes on: no request, the same end.
  fetch("41004");
  REQUIRE(mov::test::drive_until([&] { return ended.size() == 4; }, 30s));
  rate_limited("41004");
  const auto to_ndbc =
      std::ranges::count_if(rig.fake.log->requests, [](const HttpRequest& r) {
        return r.origin == mov::fetch::Origin::ndbc;
      });
  CHECK(to_ndbc == 1);
  // Another host's fetch is not touched.
  CHECK_FALSE(coops_ended);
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
      [&] { return units_of(view) == Units{.done = 1, .total = 3}; }, 30s));

  Seen seen;
  const ProgressWatch watch = view.watch(context, seen.recorder());
  REQUIRE(
      mov::test::drive_until([&] { return not seen.changes.empty(); }, 30s));
  CHECK(seen.changes == std::vector{Units{.done = 1, .total = 3}});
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
  CHECK(units_of(view) == Units{.done = 0, .total = 3});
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
        order.push_back(std::format("{}", p.units.done));
        if (p.units.done == 2) {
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
        order.push_back(std::format("{}", p.units.done));
        if (p.units.done == 2) {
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
