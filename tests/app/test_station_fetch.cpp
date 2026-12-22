// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// One station's fetch (mov/app/station_fetch.hpp; docs/gui-design.md §4.3,
// docs/chart-design.md §6.3), driven as the compare set's members will
// drive it: no Selection and no Query, a request state of the member's own
// and a sink that adopts the USGS series with view::adopt_series. A fetch
// per provider, the series stage and its sink, the outcomes that send
// nothing, start/stop/cancel, the stall timer, two fetches side by side,
// the rule that a fetch is never destroyed inside its own signals (a fetch
// dropped from them is deleted later, safely), and hidden [stress] cases
// (ctest mov_app_station_fetch_stress) that add, restart and drop fetches
// at random points, from their own signals too.

#include <QObject>
#include <QString>
#include <QTimer>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/message_capture.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

namespace {

using mov::app::Cancelled;
using mov::app::Failed;
using mov::app::Fetched;
using mov::app::FetchGeneration;
using mov::app::FetchOutcome;
using mov::app::FetchStep;
using mov::app::Idle;
using mov::app::NotOffered;
using mov::app::SentRequest;
using mov::app::Stalled;
using mov::app::StationFetch;
using mov::app::Unlisted;
using mov::providers::Network;
using mov::providers::NetworkOptions;
using mov::test::app::Coops;
using mov::test::app::coops_stations;
using mov::test::app::Ndbc;
using mov::test::app::ref;
using mov::test::app::test_now;
using mov::test::app::Usgs;
using mov::test::providers::answer;
using mov::test::providers::bytes_of;
using mov::test::providers::FakeLog;
using mov::test::providers::FakeResponse;
using mov::test::providers::FakeTransport;
using mov::test::providers::Hang;
using mov::test::providers::HttpRequest;
using mov::test::providers::is_coops;
using mov::test::providers::json;
using mov::test::providers::usgs_answer;
namespace core = mov::core;
namespace fetch = mov::fetch;
namespace view = mov::view;
using namespace std::chrono_literals;
using UsgsId = core::StationId<core::provider::Usgs>;

const auto pensacola = [] { return ref<Coops>("8729840"); };
const auto panama_city = [] { return ref<Coops>("8729108"); };
const auto buoy = [] { return ref<Ndbc>("41002"); };
const auto river = [] { return ref<Usgs>("USGS-01646500"); };

/// Whether `raw` is the series of `station`: the same provider and id.
bool is_of(const view::StationRef& station, const mov::app::RawSeries& raw) {
  const auto same = [&station]<class P>(const core::StationId<P>& id) {
    const auto* catalog_ref = std::get_if<view::CatalogRef<P>>(&station);
    return catalog_ref != nullptr and catalog_ref->id == id;
  };
  return std::visit(
      [&](const auto& fetched) { return same(fetched.value.station); }, raw);
}

/// What a StationFetch signalled, checked as it lands:
/// - a fetch's progressed and outcome carry its started's generation (a
///   Cancelled may carry a later one; Idle, Unlisted and NotOffered have no
///   started);
/// - progress never decreases within a step;
/// - a Fetched is the series of `station`, the station last started;
/// - each signal runs with notifying() true.
struct Record {
  explicit Record(const StationFetch& fetch) {
    QObject::connect(&fetch, &StationFetch::started,
                     [this, &fetch](FetchGeneration g) {
                       expect(fetch.notifying(), "started: not notifying");
                       expect(g == fetch.generation(), "started: not current");
                       expect(not started_generation or g > *started_generation,
                              "started: generation not new");
                       started_generation = g;
                       ++started;
                     });
    QObject::connect(
        &fetch, &StationFetch::progressed,
        [this, &fetch](FetchGeneration g, FetchStep step, fetch::Progress p) {
          expect(fetch.notifying(), "progressed: not notifying");
          expect(started_generation == g, "progressed: not its fetch's");
          expect(step.number >= 1 and step.number <= step.count,
                 "progressed: no such step");
          if (not progress.empty() and progress.back().first == step and
              progress_generation == g) {
            expect(p.done >= progress.back().second.done and
                       p.total >= progress.back().second.total,
                   "progressed: went back within a step");
          }
          progress_generation = g;
          progress.emplace_back(step, p);
        });
    QObject::connect(
        &fetch, &StationFetch::outcome,
        [this, &fetch](FetchGeneration g, const FetchOutcome& o) {
          expect(fetch.notifying(), "outcome: not notifying");
          const bool ended_a_fetch = std::holds_alternative<Fetched>(o) or
                                     std::holds_alternative<Failed>(o) or
                                     std::holds_alternative<Stalled>(o);
          if (ended_a_fetch) {
            expect(started_generation == g, "outcome: not its started's");
          } else if (std::holds_alternative<Cancelled>(o)) {
            expect(not started_generation or g >= *started_generation,
                   "Cancelled: an older fetch's");
          }
          if (const auto* f = std::get_if<Fetched>(&o)) {
            expect(station and is_of(*station, f->raw()),
                   "Fetched: not the station started");
          }
          outcomes.push_back(o);
          last_generation = g;
        });
    QObject::connect(&fetch, &StationFetch::staleDropped, [this] { ++stale; });
  }

  void expect(bool holds, std::string_view what) {
    if (not holds) {
      violations.emplace_back(what);
    }
  }

  template <class T>
  [[nodiscard]] const T* last() const {
    return outcomes.empty() ? nullptr : std::get_if<T>(&outcomes.back());
  }

  std::optional<view::StationRef> station;
  int started = 0;
  std::optional<FetchGeneration> started_generation;
  std::vector<std::pair<FetchStep, fetch::Progress>> progress;
  FetchGeneration progress_generation;
  std::vector<FetchOutcome> outcomes;
  FetchGeneration last_generation;
  std::size_t stale = 0;
  std::vector<std::string> violations;
};

/// The providers over a FakeTransport, a ManualTime, and Pensacola and
/// Panama City's catalog.
struct Rig {
  explicit Rig(FakeTransport::Script script, NetworkOptions options = {})
      : fake{mov::test::providers::fake_network(
            std::move(script), with_clock(std::move(options)))} {}

  static NetworkOptions with_clock(NetworkOptions options) {
    options.clock_start = test_now();
    return options;
  }

  [[nodiscard]] mov::app::FetchProviders providers() {
    return {.coops = coops, .usgs = usgs, .ndbc = ndbc};
  }
  [[nodiscard]] std::size_t aborted() const {
    return fake.log->count(FakeLog::Kind::aborted);
  }
  [[nodiscard]] std::size_t sent() const { return fake.log->requests.size(); }
  [[nodiscard]] bool hanging() {
    return mov::test::drive_until(
        [this] { return fake.transport->hanging() > 0; }, 10s);
  }

  mov::test::ManualTime time{test_now()};
  mov::test::providers::FakeNetwork fake;
  mov::providers::CoopsProvider coops{*fake.network};
  mov::providers::UsgsProvider usgs{*fake.network};
  mov::providers::NdbcProvider ndbc{*fake.network};
  std::shared_ptr<const mov::io::CoopsCatalog> catalog = coops_stations();
};

/// One station's fetch as its owner drives it: a request state of its own
/// (view::start_choice; the default range) and a sink that adopts the USGS
/// series into it (view::adopt_series) and makes the request again. The
/// sink's hook, when set, runs first (inside the sink).
class Member {
 public:
  // The analyzer does not see Qt's parent ownership: owner_ deletes the
  // fetch.
  // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks)
  Member(Rig& rig, const view::StationRef& station)
      : rig_{&rig},
        fetch_{new StationFetch{
            rig.providers(),
            [this](const UsgsId& id, core::usgs::SiteSeries series,
                   core::Time now) {
              return adopt(id, std::move(series), now);
            },
            rig.time, rig.time, &owner_}},
        record_{*fetch_} {
    choose(station);
    // A flag of its own: owner_ deletes a fetch still there after the rest
    // of the Member is gone.
    QObject::connect(fetch_, &QObject::destroyed,
                     [destroyed = destroyed_] { *destroyed = true; });
  }
  Member(const Member&) = delete;
  Member& operator=(const Member&) = delete;
  Member(Member&&) = delete;
  Member& operator=(Member&&) = delete;
  ~Member() = default;

  /// The station whose data the next start() asks.
  void choose(const view::StationRef& station) {
    state_.station = view::start_choice(station, rig_->catalog.get());
    station_ = station;
  }
  /// Starts the state's request at the clock's now.
  void start() { start_at(rig_->time.now()); }
  void start_at(core::Time now) {
    record_.station = station_;
    fetch_->start(view::edited_request(state_, now), now);
  }
  /// The request start() makes at `now`.
  [[nodiscard]] view::EditedRequest request_at(core::Time now) const {
    return view::edited_request(state_, now);
  }
  /// Stops the fetch and deletes it later: what an owner does from inside
  /// the fetch's own signals.
  void drop() {
    fetch_->stop();
    std::exchange(fetch_, nullptr)->deleteLater();
  }

  /// The request the fetch sent last (REQUIREs one).
  [[nodiscard]] SentRequest sent() const {
    const std::optional<SentRequest>& sent = fetch_->sent();
    REQUIRE(sent.has_value());
    return sent.value_or(
        SentRequest{.request = view::NothingToFetch{}, .now = core::Time{}});
  }
  [[nodiscard]] bool live() const noexcept { return fetch_ != nullptr; }
  [[nodiscard]] StationFetch& fetch() { return *fetch_; }
  [[nodiscard]] Record& record() noexcept { return record_; }
  [[nodiscard]] bool destroyed() const noexcept { return *destroyed_; }
  [[nodiscard]] const view::StationRef& station() const noexcept {
    return station_;
  }
  /// Destroys the fetch now (outside its signals, where that is allowed).
  void reset() { delete std::exchange(fetch_, nullptr); }

  /// What the sink was given, each call.
  struct Adoption {
    UsgsId station;
    core::Time now;
    bool notifying;
  };
  std::vector<Adoption> adoptions;
  /// Runs inside the sink, before the adoption.
  std::function<void()> on_adopt;

 private:
  view::EditedRequest adopt(const UsgsId& id, core::usgs::SiteSeries series,
                            core::Time now) {
    adoptions.push_back(
        Adoption{.station = id,
                 .now = now,
                 .notifying = fetch_ != nullptr and fetch_->notifying()});
    if (on_adopt) {
      on_adopt();
    }
    if (auto adopted =
            view::adopt_series(state_.station, id, std::move(series))) {
      state_.station = *std::move(adopted);
    }
    return view::edited_request(state_, now);
  }

  Rig* rig_;
  view::RequestState state_;
  view::StationRef station_ = buoy();
  /// The fetch's parent, which owns it: the fetch is deleted by
  /// drop()'s deferred delete, by reset(), or with the Member.
  QObject owner_;
  /// Null once dropped or reset.
  StationFetch* fetch_;
  Record record_;
  std::shared_ptr<bool> destroyed_ = std::make_shared<bool>(false);
};

/// The fetched value of provider value type V, or null.
template <class V>
const fetch::Fetched<V>* fetched_value(const Record& record) {
  const auto* f = record.last<Fetched>();
  return f == nullptr ? nullptr : std::get_if<fetch::Fetched<V>>(&f->raw());
}

/// Runs the loop until `member`'s fetch is not loading.
[[nodiscard]] bool settle(Member& member) {
  return mov::test::drive_until([&] { return not member.fetch().loading(); },
                                30s);
}

/// Runs the loop until every exchange sent was aborted.
[[nodiscard]] bool all_aborted(Rig& rig) {
  return mov::test::drive_until(
      [&] { return rig.aborted() == rig.sent() and rig.fake.log->live == 0; },
      10s);
}

/// Checks that no job, exchange or stale result is left, that each fetch
/// dropped was destroyed, and that nothing broke a Record's rules.
void check_clean(Rig& rig, const std::vector<Member*>& members) {
  CHECK(mov::test::drive_until(
      [&] {
        mov::test::flush_deferred_deletes();
        return rig.fake.log->live == 0 and Network::live_jobs() == 0;
      },
      10s));
  for (Member* member : members) {
    CHECK(member->record().stale == 0);
    if (member->live()) {
      CHECK(member->fetch().stale_dropped() == 0);
      CHECK(not member->fetch().notifying());
    } else {
      CHECK(member->destroyed());
    }
    for (const std::string& violation : member->record().violations) {
      FAIL_CHECK(violation);
    }
  }
}

}  // namespace

TEST_CASE("a station's request is fetched: started, progress, one outcome",
          "[app][station_fetch]") {
  Rig rig{answer};
  SECTION("CO-OPS: observed and predicted water level") {
    Member member{rig, pensacola()};
    member.start();
    CHECK(member.record().started == 1);
    CHECK(member.fetch().loading());
    const SentRequest sent = member.sent();
    CHECK(sent == SentRequest{.request = member.request_at(test_now()),
                              .now = test_now()});
    REQUIRE(settle(member));
    REQUIRE(member.record().outcomes.size() == 1);
    const auto* value =
        fetched_value<mov::providers::CoopsValue>(member.record());
    REQUIRE(value != nullptr);
    CHECK(std::holds_alternative<core::ObsVsPred>(value->value.data));
    CHECK(rig.sent() == 2);
    REQUIRE(not member.record().progress.empty());
    const auto& [step, last] = member.record().progress.back();
    CHECK(step == FetchStep{.number = 1, .count = 1});
    CHECK(last.done == last.total);
    CHECK(member.record().last_generation == member.fetch().generation());
    CHECK(rig.time.active_timers() == 0);  // the stall timer stopped
    check_clean(rig, {&member});
  }
  SECTION("NDBC: a buoy's standard-met columns") {
    Member member{rig, buoy()};
    member.start();
    REQUIRE(settle(member));
    const auto* value =
        fetched_value<mov::providers::NdbcValue>(member.record());
    REQUIRE(value != nullptr);
    CHECK(not value->value.data.columns().empty());
    check_clean(rig, {&member});
  }
}

TEST_CASE("USGS: the site's series go to the sink, then its request's data",
          "[app][station_fetch]") {
  // The series answer is held until the clock has moved on.
  Rig rig{[](const HttpRequest& r) {
    return r.url.toString().contains(QStringLiteral("data_type="))
               ? FakeResponse{.when = Hang{}}
               : answer(r);
  }};
  Member member{rig, river()};
  member.start();
  const SentRequest first = member.sent();
  CHECK(std::holds_alternative<view::SeriesFirst>(first.request));
  REQUIRE(rig.hanging());
  rig.time.advance(1min);
  const core::Time later = test_now() + 1min;
  REQUIRE(rig.fake.transport->complete(
      QStringLiteral("data_type="),
      json(bytes_of("providers/cassettes/usgs_site_series/body1.json"))));
  REQUIRE(settle(member));
  // The sink was called once, in the stage, at the clock's now then.
  REQUIRE(member.adoptions.size() == 1);
  CHECK(member.adoptions.front().station ==
        std::get<view::CatalogRef<Usgs>>(river()).id);
  CHECK(member.adoptions.front().now == later);
  CHECK(member.adoptions.front().notifying);
  // The request sent is the sink's, made at that now.
  const SentRequest sent = member.sent();
  CHECK(sent.now == later);
  CHECK(std::holds_alternative<core::ProviderRequest>(sent.request));
  CHECK(sent.request == member.request_at(later));
  const auto* value = fetched_value<mov::providers::UsgsValue>(member.record());
  REQUIRE(value != nullptr);
  CHECK(member.record().started == 1);
  CHECK(member.record().outcomes.size() == 1);
  CHECK(rig.sent() == 3);  // the series, the data's metadata, the data
  const auto has_step = [&](std::uint8_t number) {
    return std::ranges::any_of(member.record().progress, [&](const auto& e) {
      return e.first == FetchStep{.number = number, .count = 2};
    });
  };
  CHECK(has_step(1));
  CHECK(has_step(2));
  check_clean(rig, {&member});
}

TEST_CASE("USGS: what the sink returns decides the second stage",
          "[app][station_fetch]") {
  SECTION("a site with no series to ask: NotOffered") {
    Rig rig{[](const HttpRequest& r) { return usgs_answer(r, false); }};
    Member member{rig, river()};
    member.start();
    REQUIRE(settle(member));
    const auto* not_offered = member.record().last<NotOffered>();
    REQUIRE(not_offered != nullptr);
    CHECK(std::holds_alternative<core::usgs::NotOffered>(not_offered->problem));
    CHECK(rig.sent() == 1);
    check_clean(rig, {&member});
  }
  SECTION("a failed series fetch: Failed, and the sink is not called") {
    Rig rig{[](const HttpRequest& r) {
      return r.url.toString().contains(QStringLiteral("data_type="))
                 ? json(R"({"code":"bad request"})", 400)
                 : answer(r);
    }};
    Member member{rig, river()};
    member.start();
    REQUIRE(settle(member));
    CHECK(member.record().last<Failed>() != nullptr);
    CHECK(member.adoptions.empty());
    CHECK(rig.sent() == 1);
    check_clean(rig, {&member});
  }
  SECTION("a sink that does not adopt: Idle, with a warning") {
    Rig rig{answer};
    StationFetch fetch{
        rig.providers(),
        [](const UsgsId& id, const core::usgs::SiteSeries& /*series*/,
           core::Time /*now*/) -> view::EditedRequest {
          return view::SeriesFirst{.station = id};
        },
        rig.time, rig.time};
    const Record record{fetch};
    const mov::test::MessageCapture messages;
    fetch.start(
        view::SeriesFirst{.station =
                              std::get<view::CatalogRef<Usgs>>(river()).id},
        rig.time.now());
    REQUIRE(mov::test::drive_until([&] { return not fetch.loading(); }, 30s));
    CHECK(record.last<Idle>() != nullptr);
    CHECK(messages.any_contains("the USGS series were not adopted"));
    CHECK(rig.sent() == 1);
    CHECK(
        mov::test::drive_until([&] { return Network::live_jobs() == 0; }, 10s));
    CHECK(record.violations.empty());
  }
  SECTION("a sink that stops the fetch: nothing more is asked") {
    Rig rig{answer};
    Member member{rig, river()};
    member.on_adopt = [&] { member.fetch().stop(); };
    member.start();
    REQUIRE(settle(member));
    CHECK(member.adoptions.size() == 1);
    CHECK(member.record().outcomes.empty());
    CHECK(rig.sent() == 1);  // the series only
    CHECK(rig.time.active_timers() == 0);
    check_clean(rig, {&member});
  }
  SECTION("a sink that starts another request: only that one ends") {
    Rig rig{answer};
    Member member{rig, river()};
    member.on_adopt = [&] {
      member.choose(buoy());
      member.start();
    };
    member.start();
    REQUIRE(settle(member));
    CHECK(member.record().started == 2);
    REQUIRE(member.record().outcomes.size() == 1);
    CHECK(fetched_value<mov::providers::NdbcValue>(member.record()) != nullptr);
    // The buoy's request was one step, made by start().
    CHECK(member.record().progress.back().first ==
          FetchStep{.number = 1, .count = 1});
    const SentRequest sent = member.sent();
    CHECK(sent.request == member.request_at(test_now()));
    check_clean(rig, {&member});
  }
}

TEST_CASE("a request that sends nothing ends at once", "[app][station_fetch]") {
  Rig rig{answer};
  StationFetch fetch{
      rig.providers(),
      [](const UsgsId& id, const core::usgs::SiteSeries& /*series*/,
         core::Time /*now*/) -> view::EditedRequest {
        return view::SeriesFirst{.station = id};
      },
      rig.time, rig.time};
  const Record record{fetch};
  const core::Time now = rig.time.now();
  SECTION("nothing to fetch: Idle") {
    fetch.start(view::NothingToFetch{}, now);
    CHECK(record.last<Idle>() != nullptr);
  }
  SECTION("a project station: InMemory") {
    const view::ProjectStationRef project{.layer = view::LayerId{1},
                                          .station = 0};
    const view::RequestState state{.station =
                                       view::start_choice(project, nullptr)};
    fetch.start(view::edited_request(state, now), now);
    const auto* memory = record.last<mov::app::InMemory>();
    REQUIRE(memory != nullptr);
    CHECK(memory->station == project);
  }
  SECTION("a CO-OPS station without menus: Unlisted") {
    const view::RequestState state{
        .station = view::start_choice(pensacola(), nullptr)};
    fetch.start(view::edited_request(state, now), now);
    const auto* unlisted = record.last<Unlisted>();
    REQUIRE(unlisted != nullptr);
    CHECK(unlisted->station.reason == view::UnlistedReason::no_catalog);
  }
  SECTION("a range that does not fit: NotOffered") {
    const core::Time edge{std::chrono::milliseconds{-core::max_abs_time_ms}};
    const view::RequestState state{.station =
                                       view::start_choice(buoy(), nullptr)};
    fetch.start(view::edited_request(state, edge), edge);
    const auto* not_offered = record.last<NotOffered>();
    REQUIRE(not_offered != nullptr);
    CHECK(std::holds_alternative<core::RangeOutOfBounds>(not_offered->problem));
  }
  CHECK(record.outcomes.size() == 1);
  CHECK(record.started == 0);
  CHECK(not fetch.loading());
  CHECK(fetch.sent().has_value());
  CHECK(rig.sent() == 0);
  CHECK(rig.time.active_timers() == 0);
  CHECK(record.violations.empty());
}

TEST_CASE("start() stops the fetch in flight, whose outcome never comes",
          "[app][station_fetch]") {
  // CO-OPS never answers; the rest at once.
  Rig rig{[](const HttpRequest& r) {
    return is_coops(r) ? FakeResponse{.when = Hang{}} : answer(r);
  }};
  Member member{rig, pensacola()};
  member.start();
  REQUIRE(rig.hanging());
  const std::size_t coops_sent = rig.sent();
  const FetchGeneration first = member.fetch().generation();
  member.choose(buoy());
  member.start();
  CHECK(member.fetch().generation() > first);
  REQUIRE(
      mov::test::drive_until([&] { return rig.aborted() == coops_sent; }, 10s));
  REQUIRE(settle(member));
  CHECK(member.record().started == 2);
  REQUIRE(member.record().outcomes.size() == 1);  // the buoy's alone
  CHECK(fetched_value<mov::providers::NdbcValue>(member.record()) != nullptr);
  check_clean(rig, {&member});
}

TEST_CASE("stop() ends nothing; cancel() ends Cancelled",
          "[app][station_fetch]") {
  Rig rig{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; }};
  Member member{rig, pensacola()};
  member.start();
  REQUIRE(rig.hanging());
  const FetchGeneration fetching = member.fetch().generation();
  SECTION("stop(): no outcome") {
    member.fetch().stop();
    CHECK(member.record().outcomes.empty());
  }
  SECTION("cancel(): Cancelled, the generation it had") {
    member.fetch().cancel();
    REQUIRE(member.record().last<Cancelled>() != nullptr);
    CHECK(member.record().last_generation == fetching);
  }
  CHECK(member.fetch().generation() > fetching);
  CHECK(not member.fetch().loading());
  CHECK(rig.time.active_timers() == 0);
  CHECK(all_aborted(rig));
  check_clean(rig, {&member});
}

TEST_CASE("cancel() with nothing loading still ends Cancelled",
          "[app][station_fetch]") {
  // Whether a cancel applies is the owner's call (SelectionFetch cancels a
  // restart due before anything loads).
  Rig rig{answer};
  Member member{rig, buoy()};
  const FetchGeneration before = member.fetch().generation();
  member.fetch().cancel();
  REQUIRE(member.record().last<Cancelled>() != nullptr);
  CHECK(member.record().last_generation == before);
  CHECK(member.fetch().generation() > before);
  CHECK(rig.sent() == 0);
  check_clean(rig, {&member});
}

TEST_CASE("a fetch without progress for the stall timeout ends Stalled",
          "[app][station_fetch]") {
  Rig rig{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; }};
  Member member{rig, buoy()};
  member.start();
  REQUIRE(rig.hanging());
  SECTION("no progress") {
    rig.time.advance(StationFetch::stall_timeout - 1s);
    CHECK(member.fetch().loading());
    rig.time.advance(1s);
    REQUIRE(member.record().last<Stalled>() != nullptr);
    CHECK(not member.fetch().loading());
    CHECK(all_aborted(rig));
  }
  SECTION("progress restarts the timer") {
    rig.time.advance(100s);
    REQUIRE(rig.fake.transport->receive(QStringLiteral("ndbc"), 100));
    REQUIRE(mov::test::drive_until(
        [&] { return not member.record().progress.empty(); }, 10s));
    rig.time.advance(100s);
    CHECK(member.fetch().loading());
    rig.time.advance(20s);
    CHECK(member.record().last<Stalled>() != nullptr);
  }
  CHECK(rig.time.active_timers() == 0);
  check_clean(rig, {&member});
}

TEST_CASE("two fetches over one Network are independent",
          "[app][station_fetch]") {
  // CO-OPS never answers; the rest at once.
  Rig rig{[](const HttpRequest& r) {
    return is_coops(r) ? FakeResponse{.when = Hang{}} : answer(r);
  }};
  Member gauge{rig, pensacola()};
  Member river_site{rig, river()};
  gauge.start();
  river_site.start();
  REQUIRE(rig.hanging());
  gauge.fetch().cancel();
  CHECK(gauge.record().last<Cancelled>() != nullptr);
  REQUIRE(settle(river_site));
  CHECK(fetched_value<mov::providers::UsgsValue>(river_site.record()) !=
        nullptr);
  CHECK(gauge.record().outcomes.size() == 1);
  CHECK(river_site.record().outcomes.size() == 1);
  check_clean(rig, {&gauge, &river_site});
}

TEST_CASE("destroying a fetch outside its signals cancels its fetch",
          "[app][station_fetch]") {
  Rig rig{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; }};
  Member member{rig, pensacola()};
  member.start();
  REQUIRE(rig.hanging());
  CHECK(not member.fetch().notifying());
  member.reset();
  CHECK(member.destroyed());
  CHECK(all_aborted(rig));
  check_clean(rig, {&member});
}

TEST_CASE("a fetch dropped from inside its own signals is deleted later",
          "[app][station_fetch]") {
  // The owner stops it and calls deleteLater (Member::drop): the stage
  // that emitted goes on with a live object, and the deferred delete runs
  // after it has returned (under ASan: no use after free).
  Rig rig{answer};
  Member member{rig, pensacola()};
  bool dropped_live = false;
  const auto drop = [&] {
    if (member.live()) {
      member.drop();
      dropped_live = not member.destroyed();
    }
  };
  SECTION("from the outcome of a fetch") {
    QObject::connect(&member.fetch(), &StationFetch::outcome, drop);
    member.start();
    REQUIRE(mov::test::drive_until([&] { return not member.live(); }, 30s));
    CHECK(member.record().last<Fetched>() != nullptr);
  }
  SECTION("from the outcome of a request that sends nothing") {
    QObject::connect(&member.fetch(), &StationFetch::outcome, drop);
    member.choose(
        view::ProjectStationRef{.layer = view::LayerId{1}, .station = 0});
    member.start();
    CHECK(not member.live());
    CHECK(member.record().last<mov::app::InMemory>() != nullptr);
  }
  SECTION("from started: nothing is sent") {
    QObject::connect(&member.fetch(), &StationFetch::started, drop);
    member.start();
    CHECK(not member.live());
    CHECK(member.record().outcomes.empty());
    CHECK(rig.sent() == 0);
  }
  SECTION("from progressed: no outcome") {
    QObject::connect(&member.fetch(), &StationFetch::progressed, drop);
    member.start();
    REQUIRE(mov::test::drive_until([&] { return not member.live(); }, 30s));
    CHECK(member.record().outcomes.empty());
  }
  SECTION("from the sink: the data is never asked") {
    member.choose(river());
    member.on_adopt = drop;
    member.start();
    REQUIRE(mov::test::drive_until([&] { return not member.live(); }, 30s));
    CHECK(member.record().outcomes.empty());
    CHECK(rig.sent() == 1);  // the series only
  }
  CHECK(dropped_live);
  mov::test::flush_deferred_deletes();
  CHECK(member.destroyed());
  check_clean(rig, {&member});
}

TEST_CASE("a fetch dropped from its stall's outcome is deleted later",
          "[app][station_fetch]") {
  // The outcome is emitted from the stall timer's callback.
  Rig rig{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; }};
  Member member{rig, buoy()};
  bool dropped_live = false;
  QObject::connect(&member.fetch(), &StationFetch::outcome, [&] {
    member.drop();
    dropped_live = not member.destroyed();
  });
  member.start();
  REQUIRE(rig.hanging());
  rig.time.advance(StationFetch::stall_timeout);
  CHECK(not member.live());
  CHECK(dropped_live);
  CHECK(member.record().last<Stalled>() != nullptr);
  CHECK(all_aborted(rig));
  check_clean(rig, {&member});
}

namespace {

/// Where a member drops itself (Member::drop) from, when armed.
enum class DropFrom : std::uint8_t { nowhere, started, progressed, outcome };

/// Members (at most 6, as in the compare set) added, restarted, cancelled,
/// stopped and dropped `count` times at random moments (0 to 3 ms apart),
/// some dropping themselves from their own signals; then every member left
/// fetches again and ends in its station's data.
void stress(Rig& rig, int count, unsigned delay_seed = 0) {
  const std::vector<view::StationRef> stations{pensacola(), panama_city(),
                                               buoy(), river()};
  const auto seed = std::random_device{}();
  INFO("action seed " << seed << ", delay seed " << delay_seed);
  std::mt19937 rng{seed};
  std::uniform_int_distribution<std::size_t> which{0, stations.size() - 1};
  std::uniform_int_distribution<int> delay_ms{0, 3};
  std::uniform_int_distribution<int> action{0, 19};
  std::uniform_int_distribution<int> drop_from{1, 3};
  // Every member made, kept to the end: a dropped one's Record is checked
  // too, and its fetch's deferred delete may still be due.
  std::vector<std::unique_ptr<Member>> members;
  std::vector<DropFrom> armed;
  const auto live = [&] {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < members.size(); ++i) {
      if (members[i]->live()) {
        out.push_back(i);
      }
    }
    return out;
  };
  const auto add = [&] {
    const std::size_t index = members.size();
    members.push_back(std::make_unique<Member>(rig, stations[which(rng)]));
    armed.push_back(DropFrom::nowhere);
    Member& member = *members.back();
    const auto drop_if = [&member, &armed, index](DropFrom here) {
      if (armed[index] == here and member.live()) {
        member.drop();
      }
    };
    QObject::connect(&member.fetch(), &StationFetch::started,
                     [drop_if] { drop_if(DropFrom::started); });
    QObject::connect(&member.fetch(), &StationFetch::progressed,
                     [drop_if] { drop_if(DropFrom::progressed); });
    QObject::connect(&member.fetch(), &StationFetch::outcome,
                     [drop_if] { drop_if(DropFrom::outcome); });
    member.start();
  };
  int remaining = count;
  QTimer timer;
  timer.setSingleShot(true);
  QObject::connect(&timer, &QTimer::timeout, [&] {
    const std::vector<std::size_t> now_live = live();
    const int act = action(rng);
    if (now_live.empty() or (act < 3 and now_live.size() < 6)) {
      add();
    } else {
      const std::size_t index =
          now_live[std::uniform_int_distribution<std::size_t>{
              0, now_live.size() - 1}(rng)];
      Member& member = *members[index];
      switch (act) {
        case 3:
          member.fetch().cancel();
          break;
        case 4:
          member.fetch().stop();
          break;
        case 5:
          member.reset();  // outside its signals: at once
          break;
        case 6:
        case 7:
          armed[index] = static_cast<DropFrom>(drop_from(rng));
          break;
        default:
          member.choose(stations[which(rng)]);
          member.start();
          break;
      }
    }
    if (--remaining > 0) {
      timer.start(std::chrono::milliseconds{delay_ms(rng)});
    }
  });
  timer.start(0);
  REQUIRE(mov::test::drive_until([&] { return remaining == 0; }, 60s));
  // Whatever the last action left, each member still there fetches again
  // and ends in its station's data (Record checks the station).
  std::vector<Member*> all;
  for (std::size_t i = 0; i < members.size(); ++i) {
    all.push_back(members[i].get());
    if (members[i]->live()) {
      armed[i] = DropFrom::nowhere;
      members[i]->start();
    }
  }
  REQUIRE(mov::test::drive_until(
      [&] {
        return std::ranges::none_of(members, [](const auto& m) {
          return m->live() and m->fetch().loading();
        });
      },
      30s));
  for (const auto& member : members) {
    if (member->live()) {
      CHECK(member->record().last<Fetched>() != nullptr);
      CHECK(member->record().last_generation == member->fetch().generation());
    }
  }
  check_clean(rig, all);
}

}  // namespace

TEST_CASE("station fetches added and dropped at random points: jobs",
          "[.][stress][app][station_fetch]") {
  // No cache: every fetch is a job, answered 0 to 2 ms after the request.
  const auto delay_seed = std::random_device{}();
  std::mt19937 delays{delay_seed};
  Rig rig{[&](const HttpRequest& r) {
            FakeResponse response = answer(r);
            response.when = std::chrono::milliseconds{
                std::uniform_int_distribution<int>{0, 2}(delays)};
            return response;
          },
          NetworkOptions{.cache_bytes = 0}};
  stress(rig, 400, delay_seed);
}

TEST_CASE("station fetches added and dropped at random points: cache hits",
          "[.][stress][app][station_fetch]") {
  // Each station's default request fetched once first: then nearly every
  // fetch is a cache hit, finished on the Network's thread.
  Rig rig{answer};
  for (const auto& station : {pensacola(), panama_city(), buoy(), river()}) {
    Member warm{rig, station};
    warm.start();
    REQUIRE(settle(warm));
  }
  stress(rig, 400);
}
