// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A job's pool tasks (docs/providers-design.md §6.3, §6.4, §10.2):
// a parse or a merge in flight stops when the fetch is cancelled, and a
// Network destroyed with a parse in flight leaves the task to end on its
// own, its continuation dropped. The spec's parse and merge spin until the
// test lets them go or their StopToken asks them to stop; they record
// which it was. Then what the job copies (only the cache's copy, and only
// when the cache would keep it), and a continuation that starts the next
// fetch from inside the job's finish.

#include <QFuture>
#include <QObject>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <expected>
#include <memory>
#include <optional>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include "mov/core/cancelled.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/wire/github.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/io/wire/service.hpp"
#include "mov/providers/chain.hpp"
#include "mov/providers/detail/job.hpp"
#include "mov/providers/detail/result_cache.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"

namespace {

namespace fetch = mov::fetch;
using namespace mov::providers;
using namespace mov::test::providers;

/// What a spinning task saw. Shared with the pool: atomics only.
struct Gate {
  std::atomic<bool> entered{false};
  std::atomic<bool> release{false};
  std::atomic<bool> stopped{false};
  std::atomic<bool> left{false};
};

Gate parse_gate;
Gate merge_gate;

void reset(Gate& g) {
  g.entered = false;
  g.release = false;
  g.stopped = false;
  g.left = false;
}

/// Spins until released or asked to stop; true when stopped.
bool spin(Gate& g, const mov::core::StopToken& stop) {
  g.entered = true;
  while (not g.release.load()) {
    if (stop.stop_requested()) {
      g.stopped = true;
      g.left = true;
      return true;
    }
    std::this_thread::yield();
  }
  g.left = true;
  return false;
}

struct SpinRequest {};
struct SpinUnit {};
struct SpinTarget {};

/// One unit of one exchange (GitHub's latest release URL, never sent: the
/// FakeTransport answers).
struct SpinSpec {
  using Request = SpinRequest;
  using Unit = SpinUnit;
  using Target = SpinTarget;
  using Parsed = int;
  using Part = int;
  using Value = int;

  static std::expected<std::vector<Unit>, fetch::Error> initial(
      const Request& /*r*/, mov::core::Time /*now*/) {
    return std::vector<Unit>{Unit{}};
  }
  static std::vector<Target> targets(const Request& /*r*/, const Unit& /*u*/) {
    return {Target{}};
  }
  static fetch::WireRequest wire(const Target& /*t*/) {
    return {.target = mov::io::wire::github::latest_release_target(),
            .method = fetch::Get{}};
  }
  static fetch::Origin origin(const Target& t) {
    return mov::io::wire::origin_of(wire(t).target);
  }
  static fetch::UnitLabel label(const Request& /*r*/, const Unit& /*u*/) {
    return fetch::LatestRelease{};
  }
  static std::expected<std::vector<Unit>, fetch::Error> next(
      const Request& /*r*/, const Unit& /*u*/,
      const fetch::UnitOutcome<Parsed>& /*outcome*/) {
    return std::vector<Unit>{};
  }
  static fetch::ParseResult<Parsed> parse(const Target& /*t*/,
                                          const fetch::Body& /*body*/,
                                          const mov::io::ReadContext& ctx) {
    if (spin(parse_gate, ctx.stop)) {
      return std::unexpected{fetch::Error{mov::core::Cancelled{}}};
    }
    return mov::io::Read<fetch::SlotResult<Parsed>>{.value = 1, .warnings = {}};
  }
  static Part into_part(fetch::Received<Parsed> received) {
    return std::move(received).into_first();
  }
  static bool has_data(const Part& /*p*/) { return true; }
  static std::expected<mov::io::Read<Value>, fetch::Error> merge(
      const Request& /*r*/, const std::vector<Part>& parts,
      const mov::core::StopToken& stop) {
    if (spin(merge_gate, stop)) {
      return std::unexpected{fetch::Error{mov::core::Cancelled{}}};
    }
    return mov::io::Read<Value>{.value = static_cast<int>(parts.size()),
                                .warnings = {}};
  }
};

static_assert(fetch::WireSpec<SpinSpec>);
using Plan = fetch::OneStage<SpinSpec>;

QFuture<Result<int>> start(Network& network) {
  return raw(detail::start_job<Plan, int>(
      network, SpinRequest{}, FetchOptions{}, [](int v) { return v; }));
}

/// The same of a service on `O`, which can say "busy" in its body: too many
/// requests, and to wait for a second.
template <fetch::Origin O>
struct BusySpec : SpinSpec {
  static fetch::WireRequest wire(const Target& /*t*/) {
    return {
        .target =
            mov::io::wire::Composed{.origin = O, .path = "/data", .query = {}},
        .method = fetch::Get{}};
  }
  static fetch::Origin origin(const Target& /*t*/) { return O; }
  static fetch::ParseResult<Parsed> parse(const Target& target,
                                          const fetch::Body& body,
                                          const mov::io::ReadContext& ctx) {
    auto parsed = SpinSpec::parse(target, body, ctx);
    if (parsed and body.text == "busy") {
      return std::unexpected{
          fetch::refused(mov::io::wire::ServiceError::rate_limited(
              O, body.text, std::chrono::seconds{1}))};
    }
    return parsed;
  }
};
template <fetch::Origin O>
QFuture<Result<int>> start_busy(Network& network) {
  return raw(detail::start_job<fetch::OneStage<BusySpec<O>>, int>(
      network, SpinRequest{}, FetchOptions{}, [](int v) { return v; }));
}

FakeNetwork answering() {
  return fake_network([](const HttpRequest&) {
    return FakeResponse{.what = FakeAnswer{.body = "{}"}};
  });
}

}  // namespace

TEST_CASE("a cancelled fetch stops its parse", "[providers][job][cancel]") {
  reset(parse_gate);
  reset(merge_gate);
  auto fake = answering();
  QFuture<Result<int>> f = start(*fake.network);
  REQUIRE(
      mov::test::drive_until([] { return parse_gate.entered.load(); }, 30s));
  f.cancelChain();
  CHECK(finish(f) == std::unexpected{mov::test::DriveError::canceled});
  REQUIRE(mov::test::drive_until([] { return parse_gate.left.load(); }, 30s));
  CHECK(parse_gate.stopped);
  CHECK(not merge_gate.entered);
}

TEST_CASE("a cancelled fetch stops its merge", "[providers][job][cancel]") {
  reset(parse_gate);
  reset(merge_gate);
  parse_gate.release = true;
  auto fake = answering();
  QFuture<Result<int>> f = start(*fake.network);
  REQUIRE(
      mov::test::drive_until([] { return merge_gate.entered.load(); }, 30s));
  f.cancelChain();
  CHECK(finish(f) == std::unexpected{mov::test::DriveError::canceled});
  REQUIRE(mov::test::drive_until([] { return merge_gate.left.load(); }, 30s));
  CHECK(merge_gate.stopped);
}

TEST_CASE("a released parse and merge finish the fetch", "[providers][job]") {
  reset(parse_gate);
  reset(merge_gate);
  parse_gate.release = true;
  merge_gate.release = true;
  auto fake = answering();
  const auto r = finish(start(*fake.network));
  REQUIRE(r);
  REQUIRE(*r);
  CHECK((*r)->value == 1);
  CHECK(not parse_gate.stopped);
  CHECK(not merge_gate.stopped);
}

TEST_CASE("a pause that a body asks for begins before the next request",
          "[providers][job][gate]") {
  reset(parse_gate);
  reset(merge_gate);
  merge_gate.release = true;
  // One exchange at a time there, half a second apart. Job A's first body says
  // that the service is busy, and takes longer to read than that.
  std::vector<std::chrono::steady_clock::time_point> sent;
  auto fake = fake_network([&sent](const HttpRequest&) {
    sent.push_back(std::chrono::steady_clock::now());
    return FakeResponse{
        .what = FakeAnswer{.body = sent.size() == 1 ? "busy" : "{}"}};
  });
  const QFuture<Result<int>> a =
      start_busy<fetch::Origin::qld_water>(*fake.network);
  const QFuture<Result<int>> b =
      start_busy<fetch::Origin::qld_water>(*fake.network);
  REQUIRE(
      mov::test::drive_until([] { return parse_gate.entered.load(); }, 30s));
  CHECK_FALSE(mov::test::drive_until([&] { return sent.size() > 1; }, 800ms));
  const auto released = std::chrono::steady_clock::now();
  parse_gate.release = true;
  const auto of_a = mov::test::drive(a, 60s);
  REQUIRE(of_a);
  CHECK(of_a->has_value());
  REQUIRE(finish(b));
  REQUIRE(sent.size() == 3);
  CHECK(sent[1] - released >= 900ms);
}

TEST_CASE("the next request does not wait for a body to be read elsewhere",
          "[providers][job][gate]") {
  reset(parse_gate);
  reset(merge_gate);
  merge_gate.release = true;
  auto fake = answering();
  const QFuture<Result<int>> a =
      start_busy<fetch::Origin::github>(*fake.network);
  const QFuture<Result<int>> b =
      start_busy<fetch::Origin::github>(*fake.network);
  REQUIRE(mov::test::drive_until([&] { return fake.log->requests.size() == 2; },
                                 30s));
  parse_gate.release = true;
  REQUIRE(mov::test::drive(a, 60s));
  REQUIRE(finish(b));
}

TEST_CASE("a Network destroyed with a parse in flight",
          "[providers][job][cancel]") {
  // The job is gone; the parse sees its stop, ends, and its
  // continuation (with the job as context) never runs.
  reset(parse_gate);
  reset(merge_gate);
  auto fake = answering();
  const QFuture<Result<int>> f = start(*fake.network);
  REQUIRE(
      mov::test::drive_until([] { return parse_gate.entered.load(); }, 30s));
  fake.network.reset();
  CHECK(f.isCanceled());
  REQUIRE(mov::test::drive_until([] { return parse_gate.left.load(); }, 30s));
  CHECK(parse_gate.stopped);
  mov::test::flush_deferred_deletes();
  CHECK(Network::live_jobs() == 0);
  CHECK(not merge_gate.entered);
}

// ---- copies and the cache's copy
// ---------------------------------------------

namespace {

/// Counts its copies; a move is free.
struct Counted {
  static inline std::atomic<int> copies{0};
  int value{0};

  Counted() = default;
  explicit Counted(int v) : value{v} {}
  Counted(const Counted& other) : value{other.value} { ++copies; }
  Counted& operator=(const Counted& other) {
    value = other.value;
    ++copies;
    return *this;
  }
  Counted(Counted&&) noexcept = default;
  Counted& operator=(Counted&&) noexcept = default;
  ~Counted() = default;
};

/// SpinSpec without the spinning, whose value counts its copies.
struct CountSpec : SpinSpec {
  using Value = Counted;
  static fetch::ParseResult<Parsed> parse(const Target& /*t*/,
                                          const fetch::Body& /*body*/,
                                          const mov::io::ReadContext& /*c*/) {
    return mov::io::Read<fetch::SlotResult<Parsed>>{.value = 1, .warnings = {}};
  }
  static std::expected<mov::io::Read<Value>, fetch::Error> merge(
      const Request& /*r*/, const std::vector<Part>& parts,
      const mov::core::StopToken& /*stop*/) {
    return mov::io::Read<Value>{
        .value = Counted{static_cast<int>(parts.size())}, .warnings = {}};
  }
};

static_assert(fetch::WireSpec<CountSpec>);
using CountPlan = fetch::OneStage<CountSpec>;
using CountJob = detail::Job<CountPlan, Counted>;

Head<Result<Counted>> start_counted(Network& network,
                                    CountJob::Store store = std::nullopt) {
  return detail::start_job<CountPlan, Counted>(
      network, SpinRequest{}, FetchOptions{},
      [](Counted&& c) { return std::move(c); }, std::move(store));
}

/// Consumes a fetch as every caller does (data_providers.hpp): a
/// continuation with a context that takes the future and moves the value
/// out. The value, once the loop has run it.
std::optional<int> consume(Head<Result<Counted>> head) {
  QObject context;
  std::optional<int> value;
  bool done = false;
  const KeptChain kept =
      keep(std::move(head), context, [&](QFuture<Result<Counted>> f) {
        const Result<Counted> r = take_finished(f);
        if (r) {
          value = r->value.value;
        }
        done = true;
      });
  REQUIRE(mov::test::drive_until([&] { return done; }, 30s));
  mov::test::flush_deferred_deletes();
  CHECK(Network::live_jobs() == 0);
  return value;
}

}  // namespace

TEST_CASE("a fetch's value reaches its consumer without a copy",
          "[providers][job][copies]") {
  Counted::copies = 0;
  auto fake = answering();
  CHECK(consume(start_counted(*fake.network)) == 1);
  CHECK(Counted::copies == 0);
}

TEST_CASE("the job copies a value for the cache only when it would be kept",
          "[providers][job][copies][cache]") {
  auto fake = answering();
  int inserted = 0;
  const auto store = [&inserted](bool fits) {
    return detail::CacheStore<Counted>{
        .fits = [fits](const Counted& /*value*/) { return fits; },
        .insert =
            [&inserted](detail::Cached<Counted> cached) {
              CHECK(cached.value != nullptr);
              ++inserted;
            }};
  };
  SECTION("the cache would refuse it: no copy") {
    Counted::copies = 0;
    CHECK(consume(start_counted(*fake.network, store(false))) == 1);
    CHECK(Counted::copies == 0);
    CHECK(inserted == 0);
  }
  SECTION("the cache keeps it: one copy, made on the pool") {
    Counted::copies = 0;
    CHECK(consume(start_counted(*fake.network, store(true))) == 1);
    CHECK(Counted::copies == 1);
    CHECK(inserted == 1);
  }
}

TEST_CASE("a cache that is off keeps nothing", "[providers][cache]") {
  const detail::ResultCache off{0, 0};
  CHECK(not off.enabled());
  CHECK(not off.keeps(0));
  const detail::ResultCache on{1000, 4};
  CHECK(on.enabled());
  CHECK(on.keeps(1000));
  CHECK(not on.keeps(1001));
}

TEST_CASE("how long a kept result answers", "[providers][cache]") {
  using std::chrono::minutes;
  const mov::core::Time arrived{std::chrono::sys_days{
      std::chrono::year{2026} / std::chrono::October / 1}};
  // Whether a fetch finds the answer that was kept for `term`, `later`.
  const auto found = [&](detail::CacheTerm term, CacheUse use, minutes later) {
    detail::ResultCache cache{1000, 4};
    cache.insert<int, int>(1,
                           {.value = std::make_shared<const int>(7),
                            .trail = {},
                            .asked = arrived},
                           10, term, arrived);
    CHECK_FALSE(cache.find<int, int>(2, use, arrived + later).has_value());
    return cache.find<int, int>(1, use, arrived + later).has_value();
  };
  SECTION("a range that is over, for the session, unless it is renewed") {
    constexpr detail::CacheTerm term{.settled = true};
    CHECK(term.worth_keeping());
    CHECK(found(term, CacheUse::read, minutes{0}));
    CHECK(found(term, CacheUse::read, minutes{10'000}));
    CHECK_FALSE(found(term, CacheUse::renew, minutes{0}));
    CHECK_FALSE(found(term, CacheUse::renew, minutes{-1}));
  }
  SECTION("a range that reaches now, until the service has newer data") {
    constexpr detail::CacheTerm term{.settled = false,
                                     .update_interval = minutes{15}};
    CHECK(term.worth_keeping());
    for (const CacheUse use : {CacheUse::read, CacheUse::renew}) {
      CHECK(found(term, use, minutes{14}));
      CHECK_FALSE(found(term, use, minutes{15}));
      // The clock was set back.
      CHECK_FALSE(found(term, use, minutes{-1}));
      // The range is over by then, but it was asked for before it was.
      CHECK_FALSE(found(term, use, minutes{10'000}));
    }
  }
  SECTION("a range that is over is renewed once per update") {
    constexpr detail::CacheTerm term{.settled = true,
                                     .update_interval = minutes{15}};
    CHECK(found(term, CacheUse::renew, minutes{14}));
    CHECK_FALSE(found(term, CacheUse::renew, minutes{15}));
    CHECK(found(term, CacheUse::read, minutes{15}));
  }
  SECTION("without an interval a range that reaches now is never kept") {
    constexpr detail::CacheTerm term{.settled = false};
    CHECK_FALSE(term.worth_keeping());
    CHECK_FALSE(found(term, CacheUse::read, minutes{0}));
  }
}

namespace {

constexpr mov::core::Time october{
    std::chrono::sys_days{std::chrono::year{2026} / std::chrono::October / 1}};
constexpr detail::CacheTerm over{.settled = true};
constexpr detail::CacheTerm quarter_hour{
    .settled = false, .update_interval = std::chrono::minutes{15}};

/// Keeps `value` for request `key`, asked for at `asked`.
void keep_in(detail::ResultCache& cache, int key, int value,
             mov::core::Time asked, mov::core::Time now,
             detail::CacheTerm term = over) {
  cache.insert<int, int>(key,
                         {.value = std::make_shared<const int>(value),
                          .trail = {},
                          .asked = asked},
                         10, term, now);
}

/// The value that is kept for `key`, if it answers at `now`.
std::optional<int> kept(detail::ResultCache& cache, int key,
                        mov::core::Time now) {
  return cache.find<int, int>(key, CacheUse::read, now)
      .transform([](const detail::Hit<int>& hit) { return *hit.cached.value; });
}

}  // namespace

TEST_CASE("of two equal requests in flight the later one is kept",
          "[providers][cache]") {
  using std::chrono::minutes;
  detail::ResultCache cache{1000, 4};
  const auto now = october + minutes{10};
  SECTION("when it ends first") {
    keep_in(cache, 1, 2, october + minutes{3}, now);
    keep_in(cache, 1, 1, october, now);
    CHECK(kept(cache, 1, now) == 2);
  }
  SECTION("when it ends last") {
    keep_in(cache, 1, 1, october, now);
    keep_in(cache, 1, 2, october + minutes{3}, now);
    CHECK(kept(cache, 1, now) == 2);
  }
  CHECK(cache.size() == 1);
  CHECK(cache.bytes() == 10);
}

TEST_CASE("an answer that is too old to give makes room first",
          "[providers][cache]") {
  using std::chrono::minutes;
  detail::ResultCache cache{1000, 2};
  keep_in(cache, 1, 1, october, october);
  keep_in(cache, 2, 2, october, october, quarter_hour);
  const auto now = october + minutes{15};
  // 1 is the least recently used, and still answers; 2 never will again.
  keep_in(cache, 3, 3, now, now, quarter_hour);
  CHECK(cache.size() == 2);
  CHECK(cache.bytes() == 20);
  CHECK(kept(cache, 1, now) == 1);
  CHECK(kept(cache, 3, now) == 3);
  // With none too old, the least recently used goes.
  keep_in(cache, 4, 4, now, now);
  CHECK(kept(cache, 1, now) == std::nullopt);
  CHECK(kept(cache, 3, now) == 3);
}

TEST_CASE("a continuation on the Network's thread may start the next fetch",
          "[providers][job]") {
  // The job's promise finishes last: the continuation runs inside it (a
  // context on this thread), and the fetch it starts finds the first job
  // retired, its gate place free.
  auto fake = answering();
  QObject context;
  std::optional<int> second;
  bool done = false;
  KeptChain next;
  const KeptChain first = keep(
      start_counted(*fake.network), context, [&](QFuture<Result<Counted>> f) {
        CHECK(take_finished(f).has_value());
        next = keep(start_counted(*fake.network), context,
                    [&](QFuture<Result<Counted>> g) {
                      const auto r = take_finished(g);
                      second =
                          r ? std::optional<int>{r->value.value} : std::nullopt;
                      done = true;
                    });
      });
  REQUIRE(mov::test::drive_until([&] { return done; }, 30s));
  CHECK(second == 1);
  CHECK(fake.log->requests.size() == 2);
  mov::test::flush_deferred_deletes();
  CHECK(Network::live_jobs() == 0);
}
