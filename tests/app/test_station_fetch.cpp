// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// One station's fetch (mov/app/station_fetch.hpp; docs/gui-design.md §4.3,
// docs/chart-design.md §6.3), driven as the compare set's members will
// drive it: no Selection and no Query, a request state of the member's own
// and a sink that adopts the USGS series with view::adopt_series. A fetch
// per provider, the series stage and its sink, the outcomes that send
// nothing, start/stop/cancel and one outcome per generation, the stall
// timer (across the USGS stage switch too), fetches side by side (one
// request twice, as jobs and as cache hits), the stale drop a stop made
// inside keep() leads to, the stage_ guard, the rule that a fetch is never
// destroyed inside its own signals (a fetch dropped from them is deleted
// later, safely), and hidden [stress] cases (ctest
// mov_app_station_fetch_stress; MOV_STRESS_SEED replays the actions) that
// add, restart, cancel and drop fetches at random points, from their own
// signals and sink too.

#include <QObject>
#include <QString>
#include <QTimer>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/env.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/message_capture.hpp"
#include "mov/test/must.hpp"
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
using mov::test::GlobalPool;
using mov::test::must;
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
using mov::test::providers::hang;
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
/// - one outcome per generation;
/// - a fetch's progressed and its Fetched, Failed, Stalled or Cancelled
///   carry its started's generation (Idle, InMemory, Unlisted and
///   NotOffered may have no started);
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
        [this, &fetch](FetchGeneration g, const mov::app::FetchProgress& p) {
          expect(fetch.notifying(), "progressed: not notifying");
          expect(started_generation == g, "progressed: not its fetch's");
          expect(p.step.number >= 1 and p.step.number <= p.step.count,
                 "progressed: no such step");
          if (not progress.empty() and progress.back().step == p.step and
              progress_generation == g) {
            expect(p != progress.back(), "progressed: nothing new");
            const auto units = p.units.value_or(fetch::Units{});
            const auto before = progress.back().units.value_or(fetch::Units{});
            expect(units.done >= before.done and units.total >= before.total,
                   "progressed: went back within a step");
          }
          progress_generation = g;
          progress.push_back(p);
        });
    QObject::connect(
        &fetch, &StationFetch::outcome,
        [this, &fetch](FetchGeneration g, const FetchOutcome& o) {
          expect(fetch.notifying(), "outcome: not notifying");
          expect(ended.insert(g.value).second,
                 "outcome: a second one for its generation");
          const bool ended_a_fetch = std::holds_alternative<Fetched>(o) or
                                     std::holds_alternative<Failed>(o) or
                                     std::holds_alternative<Stalled>(o) or
                                     std::holds_alternative<Cancelled>(o);
          if (ended_a_fetch) {
            expect(started_generation == g, "outcome: not its started's");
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
  std::vector<mov::app::FetchProgress> progress;
  FetchGeneration progress_generation;
  std::vector<FetchOutcome> outcomes;
  FetchGeneration last_generation;
  /// The generations that had their outcome.
  std::set<std::uint64_t> ended;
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
    return data_providers.refs();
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
  mov::test::providers::DataProviderSet data_providers{*fake.network};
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
            rig.providers(), fetch::Priority::interactive,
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
  /// The range the next start() asks.
  void choose_range(core::QueryRange range) { state_.range = range; }
  /// Starts the state's request at the clock's now.
  void start(mov::app::RequestBudget* budget = nullptr) {
    start_at(rig_->time.now(), budget);
  }
  void start_at(core::Time now, mov::app::RequestBudget* budget = nullptr) {
    record_.station = station_;
    fetch_->start(view::edited_request(state_, now), now,
                  mov::providers::CacheUse::read, budget);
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
  void reset() {
    // Its parent, owner_, would delete it only later.
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
    delete std::exchange(fetch_, nullptr);
  }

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
            view::adopt_series(state_.station, id, std::move(series),
                               std::chrono::floor<std::chrono::days>(now))) {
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

/// A range that ended 3 h before the clock's now: the providers cache only
/// a range that ended at least 2 h before the Network's now (fresh data),
/// so its fetch is a cache hit once fetched.
[[nodiscard]] core::QueryRange settled_range() {
  auto range = core::TimeRange::make(test_now() - 27h, test_now() - 3h);
  REQUIRE(range.has_value());
  return core::Between{.range = *range};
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
/// dropped was destroyed, and that nothing broke a Record's rules. A stale
/// drop is allowed only where `stale` says (a stop from the progress told
/// inside keep(), StationFetch's class comment).
void check_clean(Rig& rig, const std::vector<Member*>& members,
                 std::size_t stale = 0) {
  CHECK(mov::test::drive_until(
      [&] {
        mov::test::flush_deferred_deletes();
        return rig.fake.log->live == 0 and Network::live_jobs() == 0;
      },
      10s));
  for (Member* member : members) {
    CHECK(member->record().stale == stale);
    if (member->live()) {
      CHECK(member->fetch().stale_dropped() == stale);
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
    const mov::app::FetchProgress& last = member.record().progress.back();
    CHECK(last.step == FetchStep{.number = 1, .count = 1});
    CHECK(must(last.units).done == must(last.units).total);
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
      return e.step == FetchStep{.number = number, .count = 2};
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
        rig.providers(), fetch::Priority::interactive,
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
    CHECK(messages.any_contains(
        "the USGS series of USGS-01646500 were not adopted"));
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
    CHECK(member.record().progress.back().step ==
          FetchStep{.number = 1, .count = 1});
    const SentRequest sent = member.sent();
    CHECK(sent.request == member.request_at(test_now()));
    check_clean(rig, {&member});
  }
}

TEST_CASE("a request that sends nothing ends at once", "[app][station_fetch]") {
  Rig rig{answer};
  StationFetch fetch{
      rig.providers(), fetch::Priority::interactive,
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

TEST_CASE("a fetch without the requests for it is held back",
          "[app][station_fetch]") {
  Rig rig{answer};
  mov::app::RequestBudget budget;
  SECTION("a gauge's data, that another took them from") {
    REQUIRE(budget.take(mov::app::RequestBudget::whole - 1));
    Member member{rig, pensacola()};
    member.start(&budget);
    // Observed and predicted: two.
    const auto* const held = member.record().last<mov::app::HeldBack>();
    REQUIRE(held != nullptr);
    CHECK(held->requests == 2);
    CHECK_FALSE(member.fetch().loading());
    CHECK(rig.sent() == 0);
    CHECK(rig.time.active_timers() == 0);
    // Asked by the user.
    member.start();
    REQUIRE(settle(member));
    CHECK(member.record().last<Fetched>() != nullptr);
  }
  SECTION("a site's data after its series") {
    REQUIRE(budget.take(mov::app::RequestBudget::whole - 1));
    Member member{rig, river()};
    member.start(&budget);
    REQUIRE(settle(member));
    CHECK(member.record().last<mov::app::HeldBack>() != nullptr);
    CHECK(rig.sent() == 1);
  }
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

TEST_CASE("cancel() with nothing loading does nothing",
          "[app][station_fetch]") {
  // One outcome per generation: the last one has had its own.
  Rig rig{answer};
  Member member{rig, pensacola()};
  SECTION("before any start") {
    const FetchGeneration before = member.fetch().generation();
    member.fetch().cancel();
    CHECK(member.record().outcomes.empty());
    CHECK(member.fetch().generation() == before);
  }
  SECTION("from the slot of a Fetched: no second outcome for its generation") {
    int cancels = 0;
    QObject::connect(&member.fetch(), &StationFetch::outcome, [&] {
      ++cancels;
      member.fetch().cancel();
    });
    member.start();
    REQUIRE(settle(member));
    const FetchGeneration fetched = member.fetch().generation();
    REQUIRE(member.record().outcomes.size() == 1);
    CHECK(member.record().last<Fetched>() != nullptr);
    CHECK(member.record().last_generation == fetched);
    CHECK(cancels == 1);
    member.fetch().cancel();  // later, outside any signal: still nothing
    CHECK(member.record().outcomes.size() == 1);
    CHECK(member.fetch().generation() == fetched);
  }
  CHECK(rig.sent() <= 2);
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

TEST_CASE("USGS: the stall timer restarts at the switch to the data stage",
          "[app][station_fetch]") {
  // Every exchange hangs; the series are answered by hand after 100 s.
  Rig rig{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; }};
  Member member{rig, river()};
  member.start();
  REQUIRE(rig.hanging());
  rig.time.advance(100s);
  REQUIRE(rig.fake.transport->complete(
      QStringLiteral("data_type="),
      json(bytes_of("providers/cassettes/usgs_site_series/body1.json"))));
  REQUIRE(mov::test::drive_until([&] { return rig.sent() == 2; }, 10s));
  REQUIRE(member.adoptions.size() == 1);
  // 200 s since the start, 100 s into the data stage: a fresh 120 s.
  rig.time.advance(100s);
  CHECK(member.fetch().loading());
  CHECK(member.record().outcomes.empty());
  rig.time.advance(20s);
  CHECK(member.record().last<Stalled>() != nullptr);
  // The data's exchange is aborted; the series' was answered.
  CHECK(mov::test::drive_until([&] { return rig.aborted() == 1; }, 10s));
  check_clean(rig, {&member});
}

TEST_CASE("two fetches of one request are independent",
          "[app][station_fetch]") {
  // The providers do not coalesce fetches in flight: each fetch owns its
  // head, so one owner's cancel never ends the other's (the compare
  // member of the selected station beside SelectionFetch).
  SECTION("both jobs") {
    // Answers 50 ms after the request, so exchanges are in flight.
    Rig rig{[](const HttpRequest& r) {
      FakeResponse response = answer(r);
      response.when = 50ms;
      return response;
    }};
    Member first{rig, pensacola()};
    Member second{rig, pensacola()};
    first.start();
    second.start();
    CHECK(first.sent() == second.sent());
    CHECK(Network::live_jobs() == 2);
    REQUIRE(mov::test::drive_until([&] { return rig.sent() > 0; }, 10s));
    first.fetch().cancel();
    REQUIRE(settle(second));
    CHECK(first.record().last<Cancelled>() != nullptr);
    CHECK(first.record().outcomes.size() == 1);
    CHECK(fetched_value<mov::providers::CoopsValue>(second.record()) !=
          nullptr);
    // What was aborted was the first's: the second's two exchanges (its
    // observations and predictions) were answered.
    CHECK(rig.aborted() <= 2);
    CHECK(rig.fake.log->count(FakeLog::Kind::completed) >= 2);
    CHECK(rig.fake.log->count(FakeLog::Kind::completed) + rig.aborted() ==
          rig.sent());
    check_clean(rig, {&first, &second});
  }
  SECTION("both cache hits") {
    Rig rig{answer};
    {
      Member warm{rig, pensacola()};
      warm.choose_range(settled_range());
      warm.start();
      REQUIRE(settle(warm));
    }
    const std::size_t warm_sent = rig.sent();
    Member first{rig, pensacola()};
    Member second{rig, pensacola()};
    first.choose_range(settled_range());
    second.choose_range(settled_range());
    // The pool is held, so no hit's copy ends before the cancel: a hit can
    // otherwise land inside start() (StationFetch's class comment).
    GlobalPool pool{1};
    pool.hold(1);
    REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 30s));
    first.start();
    second.start();
    CHECK(first.fetch().loading());
    CHECK(second.fetch().loading());
    first.fetch().cancel();
    CHECK(first.record().last<Cancelled>() != nullptr);
    pool.release();
    REQUIRE(settle(second));
    CHECK(first.record().last<Cancelled>() != nullptr);
    CHECK(first.record().outcomes.size() == 1);
    CHECK(fetched_value<mov::providers::CoopsValue>(second.record()) !=
          nullptr);
    CHECK(rig.sent() == warm_sent);  // hits: nothing asked again
    check_clean(rig, {&first, &second});
  }
}

namespace {

/// A buoy range wholly after the clock's now: NDBC's plan has no units, so
/// the job ends (NoData) before its head is returned, and the stage runs
/// inside keep(), after the progress {0, 0} told there.
[[nodiscard]] core::QueryRange future_range() {
  auto range = core::TimeRange::make(test_now() + 24h, test_now() + 48h);
  REQUIRE(range.has_value());
  return core::Between{.range = *range};
}

}  // namespace

TEST_CASE("a stop from the progress told inside keep() drops the result",
          "[app][station_fetch]") {
  // The one way to a stale drop (StationFetch's class comment): the stop
  // reaches no chain, pending_ holding none yet, and the stage then runs.
  // The drop is what keeps an outcome from following the stop.
  Rig rig{answer};
  Member member{rig, buoy()};
  member.choose_range(future_range());
  SECTION("stop()") {
    QObject::connect(&member.fetch(), &StationFetch::progressed,
                     [&] { member.fetch().stop(); });
    member.start();
    CHECK(member.record().progress.size() == 1);
    CHECK(member.record().outcomes.empty());
    CHECK(member.fetch().stale_dropped() == 1);
    CHECK(not member.fetch().loading());
  }
  SECTION("drop()") {
    QObject::connect(&member.fetch(), &StationFetch::progressed,
                     [&] { member.drop(); });
    member.start();
    CHECK(not member.live());
    CHECK(member.record().outcomes.empty());
  }
  CHECK(member.record().stale == 1);
  CHECK(rig.sent() == 0);
  check_clean(rig, {&member}, 1);
}

TEST_CASE("a fetch started from a stage run inside keep() stays cancellable",
          "[app][station_fetch]") {
  // The finished outer chain must not replace the inner one in pending_
  // (StationFetch::keep_stage's stage_ guard): cancel() then reaches the
  // inner job.
  Rig rig{[](const HttpRequest& r) {
    return is_coops(r) ? FakeResponse{.when = Hang{}} : answer(r);
  }};
  Member member{rig, buoy()};
  member.choose_range(future_range());
  bool once = false;
  QObject::connect(&member.fetch(), &StationFetch::outcome, [&] {
    if (not once) {
      once = true;
      member.choose(pensacola());
      member.choose_range(view::default_range);
      member.start();
    }
  });
  member.start();  // the buoy's stage ends inside keep(): Failed (NoData)
  REQUIRE(member.record().outcomes.size() == 1);
  CHECK(member.record().last<Failed>() != nullptr);
  CHECK(member.fetch().loading());  // the gauge's, started from the slot
  REQUIRE(rig.hanging());
  member.fetch().cancel();
  CHECK(member.record().last<Cancelled>() != nullptr);
  CHECK(all_aborted(rig));
  check_clean(rig, {&member});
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

// ---- The stall clock and the request gate (Q31) ----

namespace {

using Members = std::vector<std::unique_ptr<Member>>;

/// `n` buoys, 42001 and on.
[[nodiscard]] Members buoys(Rig& rig, int n) {
  Members out;
  out.reserve(static_cast<std::size_t>(n));
  for (int i = 1; i <= n; ++i) {
    out.push_back(
        std::make_unique<Member>(rig, ref<Ndbc>(std::to_string(42000 + i))));
  }
  return out;
}

/// `n` gauges over 70 days, which take several requests each.
[[nodiscard]] Members gauges(Rig& rig, int n) {
  Members out;
  out.reserve(static_cast<std::size_t>(n));
  for (int i = 0; i < n; ++i) {
    out.push_back(std::make_unique<Member>(rig, pensacola()));
    out.back()->choose_range(
        core::Between{.range = mov::test::providers::span(test_now() - 24h * 70,
                                                          test_now() - 24h)});
  }
  return out;
}

[[nodiscard]] std::vector<Member*> pointers(const Members& members) {
  return core::to_vector(
      members |
      std::views::transform([](const auto& member) { return member.get(); }));
}

/// Lets a host live or not: starts `members` together, and each time `each`
/// has passed gives every exchange under way what `respond` says. Until all
/// have ended; how long after the start each did, in their order.
template <class Respond>
[[nodiscard]] std::vector<std::chrono::milliseconds> run_at_pace(
    Rig& rig, const Members& members, std::chrono::seconds each,
    Respond respond) {
  const core::Time begin = rig.time.now();
  std::vector<std::chrono::milliseconds> ended(members.size());
  for (std::size_t i = 0; i < members.size(); ++i) {
    QObject::connect(
        &members[i]->fetch(), &StationFetch::outcome,
        [&ended, &rig, begin, i] { ended[i] = rig.time.now() - begin; });
  }
  for (const auto& member : members) {
    member->start();
  }
  const auto loading = [&] {
    return std::ranges::any_of(
        members, [](const auto& m) { return m->fetch().loading(); });
  };
  const auto answered = [&rig] {
    return rig.fake.log->count(FakeLog::Kind::completed);
  };
  while (loading()) {
    REQUIRE(mov::test::drive_until(
        [&] { return rig.fake.transport->hanging() > 0 or not loading(); },
        10s));
    rig.time.advance(each);
    std::size_t expected = answered();
    // Those under way now: what they let through waits for the next round.
    const std::vector<HttpRequest> under_way = rig.fake.log->requests;
    for (const HttpRequest& r : under_way) {
      if (rig.fake.transport->complete(r.url.toString(QUrl::FullyEncoded),
                                       respond(r))) {
        ++expected;
      }
    }
    REQUIRE(
        mov::test::drive_until([&] { return answered() >= expected; }, 10s));
  }
  return ended;
}

/// The Network's 30 s without a byte (QnamTransport).
FakeResponse silence(const HttpRequest& /*r*/) {
  return FakeResponse{.what = fetch::TransportErrc::inactivity_timeout};
}
constexpr std::chrono::seconds silence_after{30};

/// Retries that follow at once: the pace is the test's.
[[nodiscard]] NetworkOptions quick_retries() {
  return {.retry = *fetch::RetryPolicy::make(
              {.max_attempts = 8, .base = 1ms, .cap = 1ms})};
}

}  // namespace

TEST_CASE("waiting for a host that answers others is no stall",
          "[app][station_fetch][stall]") {
  Rig rig{hang};
  Members members;
  std::chrono::seconds each{};
  SECTION("six buoys, one request at a time, 25 s each") {
    members = buoys(rig, 6);
    each = 25s;
  }
  SECTION("seven gauges, two requests at a time, 40 s each") {
    members = gauges(rig, 7);
    each = 40s;
  }
  const auto ended =
      run_at_pace(rig, members, each, mov::test::providers::any_buoy);
  for (const auto& member : members) {
    CHECK(member->record().last<Fetched>() != nullptr);
  }
  // The case is one where the last waited longer than the timeout.
  CHECK(std::ranges::max(ended) > StationFetch::stall_timeout);
  check_clean(rig, pointers(members));
}

TEST_CASE("a silent host is told of in two minutes, to everyone who waits",
          "[app][station_fetch][stall]") {
  // One request after another dies without a byte. Being let through is no
  // sign of life, nor is another's timeout.
  const int n = GENERATE(1, 2, 3, 6);
  const bool of_gauges = GENERATE(false, true);
  CAPTURE(n, of_gauges);
  Rig rig{hang, quick_retries()};
  const Members members = of_gauges ? gauges(rig, n) : buoys(rig, n);
  const auto ended = run_at_pace(rig, members, silence_after, silence);
  CHECK(std::ranges::all_of(ended, [](std::chrono::milliseconds at) {
    return at == StationFetch::stall_timeout;
  }));
  for (const auto& member : members) {
    CHECK(member->record().last<Stalled>() != nullptr);
  }
  check_clean(rig, pointers(members));
}

TEST_CASE("a host whose answers begin and never end is a silent one",
          "[app][station_fetch][stall][regression]") {
  // Bryce S2: each exchange gives one byte and dies. The byte is news to the
  // station it is for, and to no other: with a sign for everyone, these were
  // told after 17 to 21 minutes.
  constexpr int n = 6;
  Rig rig{hang,
          {.retry = *fetch::RetryPolicy::make({.base = 1ms, .cap = 1ms})}};
  const Members members = buoys(rig, n);
  const core::Time begin = rig.time.now();
  std::vector<std::chrono::milliseconds> last_byte(n);
  const auto ended =
      run_at_pace(rig, members, silence_after, [&](const HttpRequest& r) {
        const QString url = r.url.toString(QUrl::FullyEncoded);
        if (rig.fake.transport->receive(url, 1)) {
          for (int i = 0; i < n; ++i) {
            const auto of = static_cast<std::size_t>(i);
            // One told at this very moment has nothing left to hear.
            if (url.contains(QString::number(42001 + i)) and
                members[of]->fetch().loading()) {
              last_byte[of] = rig.time.now() - begin;
            }
          }
        }
        return silence(r);
      });
  for (std::size_t i = 0; i < members.size(); ++i) {
    CAPTURE(i);
    CHECK(members[i]->record().last<Stalled>() != nullptr);
    // The byte is news to its own station at most (the Network tells of bytes
    // at most once a second of real time, which this test hardly takes).
    CHECK(ended[i] >= StationFetch::stall_timeout);
    CHECK(ended[i] <= last_byte[i] + StationFetch::stall_timeout);
  }
  // Those whose turn never came: two minutes.
  CHECK(std::ranges::count(ended, StationFetch::stall_timeout) >= n / 2);
  CHECK(std::ranges::max(ended) < 2 * StationFetch::stall_timeout);
  check_clean(rig, pointers(members));
}

TEST_CASE("the clock starts again when the host answers anyone",
          "[app][station_fetch][stall]") {
  // Two buoys: the second waits at the gate behind the first.
  Rig rig{hang};
  const Members two = buoys(rig, 2);
  Member& first = *two[0];
  Member& second = *two[1];
  first.start();
  second.start();
  REQUIRE(rig.hanging());
  const QString url = rig.fake.log->requests.front().url.toString();
  REQUIRE(url.contains(QStringLiteral("42001")));
  rig.time.advance(StationFetch::stall_timeout - 1ms);
  SECTION("64 KiB of a body, to the one who waits for them") {
    REQUIRE(rig.fake.transport->receive(url, 65'536));
    CHECK_FALSE(mov::test::drive_until([] { return false; }, 50ms));
    rig.time.advance(StationFetch::stall_timeout - 1ms);
    CHECK(first.fetch().loading());
    CHECK(second.fetch().loading());
    rig.time.advance(1ms);
  }
  SECTION("a first byte: the clock of the one who reads it only") {
    REQUIRE(rig.fake.transport->receive(url, 1));
    CHECK_FALSE(mov::test::drive_until([] { return false; }, 50ms));
    rig.time.advance(1ms);
    CHECK(second.record().last<Stalled>() != nullptr);
    CHECK(first.fetch().loading());
    rig.time.advance(StationFetch::stall_timeout - 1ms);
  }
  SECTION("nothing: both stall together") {
    CHECK(first.fetch().loading());
    CHECK(second.fetch().loading());
    rig.time.advance(1ms);
  }
  CHECK(first.record().last<Stalled>() != nullptr);
  CHECK(second.record().last<Stalled>() != nullptr);
  check_clean(rig, pointers(two));
}

TEST_CASE("the clock stands still in a pause the server asked for",
          "[app][station_fetch][stall]") {
  // The Network's pause runs in real time, the stall clock in the test's:
  // the pause outlasts the test.
  const std::string asked = GENERATE("119", "120");
  CAPTURE(asked);
  Rig rig{[&asked](const HttpRequest&) {
    return FakeResponse{
        .what = mov::test::providers::FakeAnswer{
            .status = 429, .body = "slow down", .retry_after = asked}};
  }};
  const Members two = buoys(rig, 2);
  Member& refused = *two[0];
  Member& behind = *two[1];
  refused.start();
  behind.start();
  const auto waits_for_server = [](Member& m) {
    return m.fetch().progress().wait == mov::app::FetchWait::server;
  };
  REQUIRE(mov::test::drive_until(
      [&] {
        rig.time.advance(100ms);
        return waits_for_server(refused) and waits_for_server(behind);
      },
      10s));
  rig.time.advance(10 * StationFetch::stall_timeout);
  CHECK(refused.fetch().loading());
  CHECK(behind.fetch().loading());
  refused.fetch().cancel();
  behind.fetch().cancel();
  CHECK(rig.sent() == 1);
  check_clean(rig, pointers(two));
}

TEST_CASE("a pause too long to wait for is told to everyone at once",
          "[app][station_fetch][stall][regression]") {
  // Those behind the refused one, and those chosen later, were told
  // after two minutes that the service had stopped sending data.
  const std::string asked = GENERATE("121", "3600");
  CAPTURE(asked);
  Rig rig{[&asked](const HttpRequest&) {
    return FakeResponse{
        .what = mov::test::providers::FakeAnswer{
            .status = 429, .body = "slow down", .retry_after = asked}};
  }};
  const Members three = buoys(rig, 3);
  const auto says_busy = [](Member& m) {
    // No time passes on the stall clock.
    REQUIRE(
        mov::test::drive_until([&] { return not m.fetch().loading(); }, 10s));
    const auto* const failed = m.record().last<Failed>();
    REQUIRE(failed != nullptr);
    CHECK(std::holds_alternative<fetch::RateLimited>(failed->failure.error));
  };
  three[0]->start();
  three[1]->start();
  says_busy(*three[0]);
  says_busy(*three[1]);
  three[2]->start();
  says_busy(*three[2]);
  CHECK(rig.sent() == 1);
  check_clean(rig, pointers(three));
}

TEST_CASE("waiting for others is told after a second, and only then",
          "[app][station_fetch]") {
  using mov::app::FetchWait;
  Rig rig{hang};
  const Members two = buoys(rig, 2);
  Member& first = *two[0];
  Member& second = *two[1];
  first.start();
  second.start();
  REQUIRE(rig.hanging());
  REQUIRE(mov::test::drive_until(
      [&] { return second.fetch().progress().units.has_value(); }, 10s));
  rig.time.advance(StationFetch::wait_told_after - 1ms);
  CHECK(second.fetch().progress().wait == FetchWait::none);
  rig.time.advance(1ms);
  CHECK(second.fetch().progress().wait == FetchWait::others);
  CHECK(first.fetch().progress().wait == FetchWait::none);
  // Its turn comes: the wait is over at once.
  first.fetch().cancel();
  REQUIRE(mov::test::drive_until(
      [&] { return second.fetch().progress().wait == FetchWait::none; }, 10s));
  second.fetch().cancel();
  check_clean(rig, pointers(two));
}

TEST_CASE("the spacing between a fetch's own requests is no wait to tell",
          "[app][station_fetch]") {
  // A gauge's requests go 200 ms apart, so it waits at the gate before each.
  Rig rig{answer};
  const Members one = gauges(rig, 1);
  Member& gauge = *one.front();
  gauge.start();
  // Each of them takes almost the time after which a wait is told.
  std::size_t answered = 0;
  REQUIRE(mov::test::drive_until(
      [&] {
        const std::size_t now = rig.fake.log->count(FakeLog::Kind::completed);
        if (std::exchange(answered, now) != now) {
          rig.time.advance(StationFetch::wait_told_after - 100ms);
        }
        return not gauge.fetch().loading();
      },
      30s));
  CHECK(gauge.record().last<Fetched>() != nullptr);
  const auto& progress = gauge.record().progress;
  CHECK(progress.size() >= 3);
  CHECK(std::ranges::all_of(progress, [](const auto& p) {
    return p.wait == mov::app::FetchWait::none;
  }));
  // One telling a request, and the plan's.
  CHECK(progress.size() <= rig.sent() + 1);
  check_clean(rig, {&gauge});
}

namespace {

/// A stress run's action seed: random, unless MOV_STRESS_SEED sets it (the
/// delay seed is the next one). It replays the sequence of actions only:
/// the Network's real millisecond timers and the pool's scheduling still
/// vary from run to run, so a failure may not repeat.
[[nodiscard]] unsigned stress_seed() {
  if (const auto text = mov::test::env("MOV_STRESS_SEED")) {
    return static_cast<unsigned>(std::stoul(*text));
  }
  return std::random_device{}();
}

/// Where an armed member acts from (once), and what it does there.
enum class From : std::uint8_t { started, progressed, outcome, sink };
enum class Act : std::uint8_t { drop, restart, cancel };
struct Armed {
  From from;
  Act act;
};

/// How a stress run paces its actions, and what it requires of them.
struct Pace {
  int actions;       ///< at least: more until min_landed is reached
  int max_delay_ms;  ///< between two actions: 0 to this (delay_bound)
  /// One action in this many also moves the clock by the stall timeout
  /// (0: never), at most 5 times (the answers' times stay in the range).
  int stall_one_in;
  /// Outcomes Fetched or Failed in the random phase, at least: completions
  /// that raced the actions, not only tickets withdrawn from the gate.
  std::size_t min_landed;
  /// Every member's range (the default: the last 3 days, never cached).
  core::QueryRange range = view::default_range;
};

/// The longest delay after `made` actions: pace.max_delay_ms, then doubled
/// for every 100 actions past pace.actions, up to about the gate's spacing
/// (300 ms). A slow or loaded machine gets the time to land completions
/// between the actions.
[[nodiscard]] int delay_bound(const Pace& pace, int made) {
  const int doublings = std::clamp((made - pace.actions) / 100, 0, 8);
  return std::min(pace.max_delay_ms << doublings,
                  std::max(pace.max_delay_ms, 300));
}

/// What the random phase did.
struct Counts {
  int actions = 0;
  std::size_t landed = 0;  ///< Fetched or Failed, before the drain
  std::size_t stalled = 0;
  std::size_t cancelled = 0;
  std::size_t sent = 0;
  std::size_t aborted = 0;
};

/// Members (at most 6, as in the compare set; four stations, so the same
/// request on the same host often runs twice) added, restarted, cancelled,
/// stopped, destroyed and armed at random moments, `pace.actions` times and
/// then until pace.min_landed fetches have landed among the actions.
/// An armed member drops itself, restarts or cancels from its own started,
/// progressed, outcome or sink. Some actions move the clock by the stall
/// timeout. Then:
/// - every member's fetch must end by itself (the clock is then moved on,
///   so a fetch that never ends shows as Stalled, not hidden by a restart);
/// - Record checks one outcome per generation throughout;
/// - every member left fetches again and ends in its station's data.
/// No range here is wholly in the future, so no stale drop is allowed
/// (StationFetch's class comment).
///
/// QTBUG-151272 (a stage attached to a finished head, then cancelled) is
/// reached here: a cache hit's copy, made on the pool, can finish before
/// its stage is attached, which then runs inside keep(). It is harmless,
/// because KeptChain::cancel leaves a finished chain alone.
void stress(Rig& rig, const Pace& pace, unsigned seed) {
  const std::vector<view::StationRef> stations{pensacola(), panama_city(),
                                               buoy(), river()};
  INFO("MOV_STRESS_SEED=" << seed);
  std::mt19937 rng{seed};
  std::uniform_int_distribution<std::size_t> which{0, stations.size() - 1};
  std::uniform_int_distribution<int> action{0, 19};
  std::uniform_int_distribution<int> from{0, 3};
  std::uniform_int_distribution<int> act{0, 2};
  std::uniform_int_distribution<int> stall{0,
                                           std::max(pace.stall_one_in, 1) - 1};
  // Every member made, kept to the end: a dropped one's Record is checked
  // too, and its fetch's deferred delete may still be due.
  std::vector<std::unique_ptr<Member>> members;
  std::vector<std::optional<Armed>> armed;
  const auto live = [&] {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < members.size(); ++i) {
      if (members[i]->live()) {
        out.push_back(i);
      }
    }
    return out;
  };
  // Runs the act armed at `here`, once.
  const auto act_on = [&](std::size_t index, From here) {
    Member& member = *members[index];
    if (not armed[index] or armed[index]->from != here or not member.live()) {
      return;
    }
    const Act what = armed[index]->act;
    armed[index].reset();
    switch (what) {
      case Act::drop:
        member.drop();
        break;
      case Act::restart:
        member.choose(stations[which(rng)]);
        member.start();
        break;
      case Act::cancel:
        member.fetch().cancel();
        break;
    }
  };
  const auto add = [&] {
    const std::size_t index = members.size();
    members.push_back(std::make_unique<Member>(rig, stations[which(rng)]));
    armed.emplace_back();
    Member& member = *members.back();
    member.choose_range(pace.range);
    QObject::connect(&member.fetch(), &StationFetch::started,
                     [&act_on, index] { act_on(index, From::started); });
    QObject::connect(&member.fetch(), &StationFetch::progressed,
                     [&act_on, index] { act_on(index, From::progressed); });
    QObject::connect(&member.fetch(), &StationFetch::outcome,
                     [&act_on, index] { act_on(index, From::outcome); });
    member.on_adopt = [&act_on, index] { act_on(index, From::sink); };
    member.start();
  };
  const auto count_of = [&]<class T>(std::type_identity<T>) {
    std::size_t n = 0;
    for (const auto& member : members) {
      n += static_cast<std::size_t>(std::ranges::count_if(
          member->record().outcomes,
          [](const FetchOutcome& o) { return std::holds_alternative<T>(o); }));
    }
    return n;
  };
  const auto landed = [&] {
    return count_of(std::type_identity<Fetched>{}) +
           count_of(std::type_identity<Failed>{});
  };
  int actions = 0;
  bool acting = true;
  int stalls = 0;
  QTimer timer;
  timer.setSingleShot(true);
  QObject::connect(&timer, &QTimer::timeout, [&] {
    const std::vector<std::size_t> now_live = live();
    const int what = action(rng);
    if (now_live.empty() or (what < 3 and now_live.size() < 6)) {
      add();
    } else {
      const std::size_t index =
          now_live[std::uniform_int_distribution<std::size_t>{
              0, now_live.size() - 1}(rng)];
      Member& member = *members[index];
      switch (what) {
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
        case 8:
          armed[index] = Armed{.from = static_cast<From>(from(rng)),
                               .act = static_cast<Act>(act(rng))};
          break;
        default:
          member.choose(stations[which(rng)]);
          member.start();
          break;
      }
    }
    if (pace.stall_one_in > 0 and stalls < 5 and stall(rng) == 0) {
      ++stalls;
      rig.time.advance(StationFetch::stall_timeout);
    }
    ++actions;
    acting = actions < pace.actions or landed() < pace.min_landed;
    if (acting) {
      timer.start(std::chrono::milliseconds{std::uniform_int_distribution<int>{
          0, delay_bound(pace, actions)}(rng)});
    }
  });
  timer.start(0);
  const bool reached = mov::test::drive_until([&] { return not acting; }, 90s);
  timer.stop();
  // Before the drain below, whose completions race no action.
  const std::size_t landed_acting = landed();
  INFO("actions " << actions << ", landed among them " << landed_acting);
  REQUIRE(reached);
  CHECK(landed_acting >= pace.min_landed);
  for (auto& slot : armed) {
    slot.reset();
  }
  // Every fetch ends by itself, on the answers alone.
  CHECK(mov::test::drive_until(
      [&] {
        return std::ranges::none_of(members, [](const auto& m) {
          return m->live() and m->fetch().loading();
        });
      },
      60s));
  const Counts counts{.actions = actions,
                      .landed = landed_acting,
                      .stalled = count_of(std::type_identity<Stalled>{}),
                      .cancelled = count_of(std::type_identity<Cancelled>{}),
                      .sent = rig.sent(),
                      .aborted = rig.aborted()};
  // A fetch that never ended would end Stalled now.
  rig.time.advance(StationFetch::stall_timeout);
  CHECK(count_of(std::type_identity<Stalled>{}) == counts.stalled);
  WARN("actions " << counts.actions << ", members " << members.size()
                  << ", landed among them " << counts.landed << ", stalled "
                  << counts.stalled << ", cancelled " << counts.cancelled
                  << ", sent " << counts.sent << ", aborted in flight "
                  << counts.aborted);
  // Each member left fetches again and ends in its station's data (Record
  // checks the station).
  std::vector<Member*> all;
  for (const auto& member : members) {
    all.push_back(member.get());
    if (member->live()) {
      member->start();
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

/// Answers 0 to 2 ms after the request (seeded by `seed`), with no cache:
/// every fetch is a job.
[[nodiscard]] FakeTransport::Script delayed_answers(unsigned seed) {
  return [delays = std::make_shared<std::mt19937>(seed)](const HttpRequest& r) {
    FakeResponse response = answer(r);
    response.when = std::chrono::milliseconds{
        std::uniform_int_distribution<int>{0, 2}(*delays)};
    return response;
  };
}

}  // namespace

TEST_CASE("station fetches added and dropped at random points: jobs",
          "[.][stress][app][station_fetch]") {
  // 400 actions 0 to 3 ms apart: most CO-OPS and NDBC tickets are withdrawn
  // from the gate (200 and 250 ms spacing) before they are sent; USGS
  // completions race the actions.
  const unsigned seed = stress_seed();
  Rig rig{delayed_answers(seed + 1), NetworkOptions{.cache_bytes = 0}};
  stress(rig,
         Pace{.actions = 400,
              .max_delay_ms = 3,
              .stall_one_in = 50,
              .min_landed = 5},
         seed);
}

TEST_CASE("station fetches added and dropped at random points: gate-paced",
          "[.][stress][app][station_fetch]") {
  // Actions 0 to 300 ms apart, about the gate's spacing: CO-OPS and NDBC
  // exchanges are admitted, so completions race the actions on every host.
  const unsigned seed = stress_seed();
  Rig rig{delayed_answers(seed + 1), NetworkOptions{.cache_bytes = 0}};
  stress(rig,
         Pace{.actions = 60,
              .max_delay_ms = 300,
              .stall_one_in = 20,
              .min_landed = 10},
         seed);
}

TEST_CASE("station fetches added and dropped at random points: cache hits",
          "[.][stress][app][station_fetch]") {
  // Each station's request over a settled range fetched once first: then
  // nearly every fetch is a cache hit, finished on the Network's thread
  // (the USGS site series too). The clock stays put, so the requests stay
  // the cached ones.
  const unsigned seed = stress_seed();
  Rig rig{answer};
  for (const auto& station : {pensacola(), panama_city(), buoy(), river()}) {
    Member warm{rig, station};
    warm.choose_range(settled_range());
    warm.start();
    REQUIRE(settle(warm));
  }
  const std::size_t warm_sent = rig.sent();
  stress(rig,
         Pace{.actions = 400,
              .max_delay_ms = 3,
              .stall_one_in = 0,
              .min_landed = 100,  // measured 242-272 over five seeds
              .range = settled_range()},
         seed);
  CHECK(rig.sent() == warm_sent);  // every fetch was a hit
}
