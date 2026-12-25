// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The data of the compare set's members (mov/app/compare_fetch.hpp;
// docs/chart-design.md §6.3): when members start, and that nothing is told
// while the set tells; the range, resolved once and settled before it is
// fetched; the seed from Details; what a row shows; a changed choice; Retry
// and Cancel; displays, two at a time; members that leave; the request gate;
// and a hidden [stress] case (ctest mov_app_compare_fetch_stress;
// MOV_STRESS_SEED replays the actions).

#include <QObject>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "details_rig.hpp"
#include "mov/app/compare_fetch.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/details.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/env.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/time_range_strings.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/range_preset.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"

namespace {

using mov::app::can_retry;
using mov::app::CompareFetch;
using mov::app::CompareRange;
using mov::app::CompareSet;
using mov::app::Loading;
using mov::app::Member;
using mov::app::MemberId;
using mov::app::MemberRowKind;
using mov::app::MemberState;
using mov::app::Ready;
using mov::app::row_kind;
using mov::providers::Network;
using mov::test::GlobalPool;
using mov::test::must;
using mov::test::app::catalog_of;
using mov::test::app::catalog_text;
using mov::test::app::Coops;
using mov::test::app::layer_of;
using mov::test::app::Ndbc;
using mov::test::app::pensacola;
using mov::test::app::ref;
using mov::test::app::river;
using mov::test::app::test_now;
using mov::test::providers::answer;
using mov::test::providers::FakeLog;
using mov::test::providers::FakeResponse;
using mov::test::providers::FakeTransport;
using mov::test::providers::Hang;
using mov::test::providers::HttpRequest;
using mov::test::providers::is_coops;
using mov::test::providers::json;
using mov::view::Measure;
namespace core = mov::core;
namespace fetch = mov::fetch;
namespace view = mov::view;
using namespace std::chrono_literals;

const auto panama_city = [] { return ref<Coops>("8729108"); };
/// Buoys 42001, 42002, ...: any_buoy answers for each.
const auto buoy = [](int n) { return ref<Ndbc>(std::to_string(42000 + n)); };

/// Every buoy answered as the recorded one.
FakeResponse any_buoy(const HttpRequest& r) {
  if (is_coops(r) or mov::test::providers::is_usgs(r)) {
    return answer(r);
  }
  HttpRequest recorded = r;
  QString url = r.url.toString();
  for (int n = 1; n <= 9; ++n) {
    url.replace(QString::number(42000 + n), QStringLiteral("41002"));
  }
  recorded.url = QUrl{url};
  return answer(recorded);
}

FakeResponse hang(const HttpRequest& /*r*/) {
  return FakeResponse{.when = Hang{}};
}

[[nodiscard]] core::Between between(core::Time begin, core::Time end) {
  return {.range = mov::test::providers::span(begin, end)};
}

/// Ended 3 h before now: cached once fetched (test_station_fetch.cpp).
[[nodiscard]] core::Between settled_range() {
  return between(test_now() - 27h, test_now() - 3h);
}

/// Details' rig with a compare set and its fetches. It checks, at every
/// stateChanged and rangeChanged, that the set is not telling.
struct Rig : mov::test::app::DetailsRig {
  explicit Rig(FakeTransport::Script script)
      : DetailsRig{std::move(script)}, compare{make()} {
    QObject::connect(compare.get(), &CompareFetch::stateChanged, &context,
                     [this](MemberId id) {
                       told_inside_set |= set.notifying();
                       ++changes[id];
                     });
    QObject::connect(compare.get(), &CompareFetch::rangeChanged, &context,
                     [this] {
                       told_inside_set |= set.notifying();
                       ++ranges;
                     });
  }

  [[nodiscard]] std::unique_ptr<CompareFetch> make() {
    return std::make_unique<CompareFetch>(
        mov::app::CompareFetchSources{
            .set = set, .query = query, .display = display, .details = details},
        providers.refs(), time, time);
  }

  MemberId add(const view::StationRef& station) {
    set.add(station);
    const auto slot = must(set.slot_of(station));
    return must(set.members()[slot.index()]).id;
  }
  /// The next turn of the event loop, for the timers.
  void turn() { time.advance(0ms); }
  [[nodiscard]] MemberState state(MemberId id) const {
    const MemberState* const s = compare->state(id);
    REQUIRE(s != nullptr);
    return *s;
  }
  [[nodiscard]] MemberRowKind kind(MemberId id,
                                   Measure measure = Measure::observed) const {
    return row_kind(state(id), measure);
  }
  [[nodiscard]] Ready ready(MemberId id) const {
    const MemberState s = state(id);
    REQUIRE(std::holds_alternative<Ready>(s));
    return std::get<Ready>(s);
  }
  /// Runs the loop until no member is Loading.
  [[nodiscard]] bool land() const {
    return mov::test::drive_until(
        [this] {
          return std::ranges::none_of(set.members(), [this](const auto& m) {
            return m and
                   std::holds_alternative<Loading>(*compare->state(m->id));
          });
        },
        30s);
  }
  /// Adds `station` and runs its fetch to its end.
  MemberId landed(const view::StationRef& station) {
    const MemberId id = add(station);
    turn();
    REQUIRE(land());
    return id;
  }
  /// Whether every job and exchange has gone.
  [[nodiscard]] bool idle() const {
    return mov::test::drive_until(
        [this] {
          mov::test::flush_deferred_deletes();
          return fake.log->live == 0 and Network::live_jobs() == 0;
        },
        10s);
  }

  QObject context;
  CompareSet set{query, {.catalogs = layers, .projects = projects}};
  std::map<MemberId, int> changes;
  int ranges = 0;
  bool told_inside_set = false;
  std::unique_ptr<CompareFetch> compare;
};

/// A CO-OPS catalog of Pensacola alone, with `capabilities`.
void install_pensacola(Rig& rig, std::string_view capabilities) {
  rig.layers.install<Coops>(layer_of<Coops>(catalog_of<Coops>(catalog_text(
      "noaa_coops",
      std::format(
          R"({{"id": "8729840", "name": "Pensacola", "lon": -87.2112, "lat": 30.4044, "coops": {}}})",
          capabilities)))));
}

/// The begin and end dates of the CO-OPS requests from the `first`th on.
[[nodiscard]] std::set<std::pair<QString, QString>> coops_dates(
    const Rig& rig, std::size_t first = 0) {
  std::set<std::pair<QString, QString>> out;
  for (std::size_t i = first; i < rig.fake.log->requests.size(); ++i) {
    const HttpRequest& r = rig.fake.log->requests[i];
    if (is_coops(r)) {
      const QUrlQuery q{r.url};
      out.emplace(q.queryItemValue(QStringLiteral("begin_date")),
                  q.queryItemValue(QStringLiteral("end_date")));
    }
  }
  return out;
}

}  // namespace

// ---- Joining ----

TEST_CASE("a member is Loading at once, and starts on the next turn",
          "[app][compare_fetch]") {
  Rig rig{answer};
  const MemberId id = rig.add(pensacola());
  CHECK(rig.kind(id) == MemberRowKind::loading);
  CHECK(rig.changes.empty());
  CHECK(not rig.compare->range());
  CHECK(rig.sent() == 0);
  rig.turn();
  const CompareRange range = must(rig.compare->range());
  CHECK(range.asked == rig.query.request().range);
  CHECK(range.resolved == core::range_at(range.asked, test_now()));
  REQUIRE(rig.land());
  CHECK(rig.kind(id) == MemberRowKind::ready);
  const Ready ready = rig.ready(id);
  CHECK(ready.arrival.station == pensacola());
  CHECK(ready.arrival.requested == range.resolved);
  CHECK(ready.shown->series().series.size() == 3);
  CHECK_FALSE(rig.told_inside_set);
}

TEST_CASE("a listener that hears of a member first sees it Loading",
          "[app][compare_fetch]") {
  Rig rig{answer};
  // Connected before the fetches: the set tells it first.
  std::unique_ptr<CompareFetch> late;
  bool loading = false;
  QObject::connect(
      &rig.set, &CompareSet::added, &rig.context, [&](const Member& member) {
        const MemberState* const s = late->state(member.id);
        loading = s != nullptr and std::holds_alternative<Loading>(*s);
      });
  late = rig.make();
  const MemberId id = rig.add(buoy(1));
  CHECK(loading);
  rig.set.remove(id);
  CHECK(late->state(id) == nullptr);
}

TEST_CASE("members there before their fetches are fetched",
          "[app][compare_fetch]") {
  Rig rig{answer};
  const MemberId id = rig.add(pensacola());
  rig.compare.reset();
  rig.compare = rig.make();
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.kind(id) == MemberRowKind::ready);
}

TEST_CASE("nothing lands while the set tells, not even a cache hit",
          "[app][compare_fetch]") {
  Rig rig{answer};
  rig.query.setCustomRange(
      settled_range().range.begin().time_since_epoch().count(),
      settled_range().range.end().time_since_epoch().count());
  rig.set.remove(rig.landed(pensacola()));
  const std::size_t sent = rig.sent();
  // A listener that takes out what has landed: the set ends the process when
  // it is told so from inside one of its signals.
  std::vector<MemberId> taken;
  QObject::connect(rig.compare.get(), &CompareFetch::stateChanged, &rig.context,
                   [&](MemberId id) {
                     if (rig.kind(id) != MemberRowKind::loading) {
                       rig.set.remove(id);
                       taken.push_back(id);
                     }
                   });
  const MemberId hit = rig.add(pensacola());
  const MemberId project = rig.add(view::ProjectStationRef{
      .layer = mov::test::app::add_project(
          rig.projects, "io/imeds/msl_small.imeds", QStringLiteral("run")),
      .station = 0});
  CHECK(taken.empty());
  rig.turn();
  REQUIRE(mov::test::drive_until([&] { return taken.size() == 2; }, 30s));
  CHECK(std::ranges::contains(taken, hit));
  CHECK(std::ranges::contains(taken, project));
  CHECK(rig.sent() == sent);
  CHECK_FALSE(rig.told_inside_set);
  CHECK(rig.idle());
}

TEST_CASE("members are independent: one fails, and is retried alone",
          "[app][compare_fetch]") {
  bool broken = true;
  Rig rig{[&broken](const HttpRequest& r) {
    const bool is_panama = r.url.toString().contains(QStringLiteral("8729108"));
    return broken and is_panama ? json("nothing here", 404) : answer(r);
  }};
  const MemberId good = rig.add(pensacola());
  const MemberId bad = rig.add(panama_city());
  const MemberId site = rig.add(river());
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.kind(good) == MemberRowKind::ready);
  CHECK(rig.kind(site) == MemberRowKind::ready);
  REQUIRE(rig.kind(bad) == MemberRowKind::failed);
  CHECK(can_retry(rig.kind(bad)));

  // Ten minutes later: the same instants, and nobody else.
  broken = false;
  rig.time.advance(10min);
  const int good_changes = rig.changes[good];
  const std::size_t before = rig.sent();
  const auto dates = coops_dates(rig);
  rig.compare->retry(bad);
  CHECK(rig.kind(bad) == MemberRowKind::loading);
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.kind(bad) == MemberRowKind::ready);
  CHECK(rig.sent() == before + 1);
  CHECK(coops_dates(rig, before) == dates);
  CHECK(rig.changes[good] == good_changes);
}

TEST_CASE("a USGS member adopts its site's series, then has its data",
          "[app][compare_fetch]") {
  Rig rig{answer};
  const MemberId id = rig.landed(river());
  CHECK(rig.kind(id) == MemberRowKind::ready);
  const Member* const member = rig.set.find(id);
  REQUIRE(member != nullptr);
  const auto* const site = std::get_if<view::UsgsChoice>(&member->choice);
  REQUIRE(site != nullptr);
  CHECK(site->series.has_value());
  CHECK(rig.ready(id).arrival.request.station ==
        view::station_choice(member->choice));
}

TEST_CASE("a project station waits for C30, and asks nothing",
          "[app][compare_fetch]") {
  Rig rig{answer};
  const auto layer = mov::test::app::add_project(
      rig.projects, "io/imeds/msl_small.imeds", QStringLiteral("run"));
  const MemberId id =
      rig.landed(view::ProjectStationRef{.layer = layer, .station = 0});
  CHECK(rig.kind(id) == MemberRowKind::in_memory);
  CHECK_FALSE(can_retry(rig.kind(id)));
  CHECK(rig.sent() == 0);
}

// ---- What a row shows ----

TEST_CASE("a member has values of the measure, sits out, or is empty",
          "[app][compare_fetch]") {
  Rig rig{[](const HttpRequest& r) {
    if (r.url.toString().contains(QStringLiteral("42002"))) {
      return json("Not Found", 404);
    }
    return any_buoy(r);
  }};
  const MemberId gauge = rig.landed(pensacola());
  const MemberId waves = rig.landed(buoy(1));
  const MemberId nothing = rig.landed(buoy(2));
  CHECK(rig.kind(gauge, Measure::observed) == MemberRowKind::ready);
  CHECK(rig.kind(gauge, Measure::predicted) == MemberRowKind::ready);
  CHECK(rig.kind(gauge, Measure::residual) == MemberRowKind::ready);
  CHECK(rig.kind(waves, Measure::observed) == MemberRowKind::ready);
  CHECK(rig.kind(waves, Measure::predicted) == MemberRowKind::sits_out);
  CHECK(rig.kind(waves, Measure::residual) == MemberRowKind::sits_out);
  // The station answered that it has nothing: no failure, and no Retry.
  for (const Measure m :
       {Measure::observed, Measure::predicted, Measure::residual}) {
    CHECK(rig.kind(nothing, m) == MemberRowKind::empty);
  }
}

TEST_CASE("which rows offer Retry", "[app][compare_fetch]") {
  using enum MemberRowKind;
  CHECK(row_kind(mov::app::Stalled{}, Measure::observed) == stalled);
  CHECK(row_kind(mov::app::Cancelled{}, Measure::observed) == cancelled);
  CHECK(row_kind(mov::app::Failed{.failure = {.error = fetch::TaskFailed{},
                                              .unit = std::nullopt}},
                 Measure::observed) == failed);
  for (const auto kind : {failed, stalled, cancelled}) {
    CHECK(can_retry(kind));
  }
  for (const auto kind :
       {loading, ready, empty, sits_out, not_offered, unlisted, in_memory}) {
    CHECK_FALSE(can_retry(kind));
  }
}

// ---- The range ----

TEST_CASE("the range is resolved once, for whoever joins",
          "[app][compare_fetch]") {
  Rig rig{answer};
  rig.landed(pensacola());
  const auto range = rig.compare->range();
  rig.time.advance(2h);
  const MemberId later = rig.landed(panama_city());
  CHECK(rig.compare->range() == range);
  CHECK(rig.ready(later).arrival.requested == must(range).resolved);
  CHECK(coops_dates(rig).size() == 1);
  // The Query's range is Details', not the set's.
  rig.query.setCustomRange(
      settled_range().range.begin().time_since_epoch().count(),
      settled_range().range.end().time_since_epoch().count());
  rig.time.advance(1min);
  CHECK(rig.compare->range() == range);
}

TEST_CASE("an empty set has no range; its next member takes the Query's",
          "[app][compare_fetch]") {
  Rig rig{answer};
  rig.set.remove(rig.landed(pensacola()));
  CHECK_FALSE(rig.compare->range());
  rig.compare->set_range(settled_range());
  CHECK_FALSE(rig.compare->range());
  rig.time.advance(1h);
  rig.landed(pensacola());
  CHECK(must(rig.compare->range()).resolved ==
        core::range_at(rig.query.request().range, test_now() + 1h));
}

TEST_CASE("a dragged range is fetched once, when it has settled",
          "[app][compare_fetch]") {
  Rig rig{any_buoy};
  const MemberId a = rig.add(pensacola());
  const MemberId b = rig.add(panama_city());
  rig.turn();
  REQUIRE(rig.land());
  const std::size_t before = rig.sent();
  const auto old = must(rig.compare->range()).resolved;
  // Forty steps, 50 ms apart.
  for (int i = 1; i <= 40; ++i) {
    rig.compare->set_range(
        between(test_now() - 30h - i * 1h, test_now() - 10h));
    rig.time.advance(50ms);
  }
  CHECK(rig.sent() == before);
  CHECK(rig.kind(a) == MemberRowKind::ready);
  // Asked at once, for the field that shows it; fetched later.
  const auto last = between(test_now() - 70h, test_now() - 10h);
  CHECK(must(rig.compare->range()).asked == core::QueryRange{last});
  CHECK(must(rig.compare->range()).resolved == old);
  // One that joins meanwhile waits too, or it would be asked twice.
  const MemberId c = rig.add(river());
  rig.time.advance(CompareFetch::range_settle - 51ms);
  CHECK(rig.sent() == before);
  rig.time.advance(1ms);
  CHECK(must(rig.compare->range()).resolved == last.range);
  CHECK(rig.kind(a) == MemberRowKind::loading);
  REQUIRE(rig.land());
  for (const MemberId id : {a, b, c}) {
    CHECK(rig.ready(id).arrival.requested == last.range);
  }
  // Observed and predicted of one, predicted of the other: once.
  const auto& sent = rig.fake.log->requests;
  CHECK(
      std::ranges::count_if(sent.begin() + static_cast<std::ptrdiff_t>(before),
                            sent.end(), is_coops) == 3);
}

TEST_CASE("a range put back is not fetched again", "[app][compare_fetch]") {
  Rig rig{answer};
  const MemberId id = rig.landed(pensacola());
  const std::size_t before = rig.sent();
  const int changes = rig.changes[id];
  const core::QueryRange asked = must(rig.compare->range()).asked;
  const int ranges = rig.ranges;
  rig.compare->set_range(settled_range());
  CHECK(rig.ranges == ranges + 1);  // told at once
  rig.time.advance(100ms);
  rig.compare->set_range(asked);
  rig.time.advance(CompareFetch::range_settle);
  CHECK(rig.kind(id) == MemberRowKind::ready);
  CHECK(rig.changes[id] == changes);
  CHECK(rig.sent() == before);
}

TEST_CASE("a refresh moves a Latest range on, and leaves a fixed one",
          "[app][compare_fetch]") {
  Rig rig{answer};
  const MemberId id = rig.landed(pensacola());
  rig.time.advance(1h);
  rig.compare->refresh();
  rig.turn();
  CHECK(rig.kind(id) == MemberRowKind::loading);
  REQUIRE(rig.land());
  CHECK(rig.ready(id).arrival.requested ==
        core::range_at(rig.query.request().range, test_now() + 1h));

  rig.compare->set_range(settled_range());
  rig.time.advance(CompareFetch::range_settle);
  REQUIRE(rig.land());
  const std::size_t before = rig.sent();
  rig.time.advance(1h);
  rig.compare->refresh();
  rig.turn();
  CHECK(rig.kind(id) == MemberRowKind::ready);
  CHECK(rig.sent() == before);
}

// ---- The seed ----

TEST_CASE("the selected station's member takes Details' series",
          "[app][compare_fetch]") {
  Rig rig{answer};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  const Ready shown = std::get<Ready>(rig.details.state());
  const std::size_t before = rig.sent();
  rig.time.advance(20min);

  SECTION("as they are shown, with Details' range") {
    const MemberId id = rig.add(pensacola());
    CHECK(rig.kind(id) == MemberRowKind::loading);
    rig.turn();
    CHECK(rig.ready(id).shown == shown.shown);
    CHECK(rig.ready(id).arrival.fetched == shown.arrival.fetched);
    CHECK(must(rig.compare->range()).resolved == shown.arrival.requested);
    CHECK(rig.sent() == before);
    CHECK_FALSE(rig.told_inside_set);

    // The others are asked for the same instants.
    const MemberId other = rig.landed(panama_city());
    CHECK(rig.ready(other).arrival.requested == shown.arrival.requested);
    CHECK(rig.sent() == before + 1);
  }
  SECTION("when it is not the first to join, in the same turn") {
    rig.add(panama_city());
    const MemberId id = rig.add(pensacola());
    rig.turn();
    CHECK(rig.ready(id).shown == shown.shown);
    CHECK(must(rig.compare->range()).resolved == shown.arrival.requested);
  }
  SECTION("over another range it is fetched") {
    rig.landed(panama_city());
    REQUIRE(must(rig.compare->range()).resolved != shown.arrival.requested);
    const std::size_t sent = rig.sent();
    rig.landed(pensacola());
    CHECK(rig.sent() == sent + 2);
  }
  SECTION("in the units of now, from the same series") {
    const MemberId id = rig.add(pensacola());
    rig.display.chooseUnits(1);
    rig.turn();
    REQUIRE(rig.land());
    CHECK(rig.ready(id).inputs == rig.inputs());
    CHECK(rig.ready(id).arrival.raw == shown.arrival.raw);
    CHECK(rig.sent() == before);
  }
  SECTION("a Query already at another range gives that one") {
    const MemberId id = rig.add(pensacola());
    rig.query.setCustomRange(
        settled_range().range.begin().time_since_epoch().count(),
        settled_range().range.end().time_since_epoch().count());
    // The fetch's turn before Details'.
    rig.turn();
    CHECK(must(rig.compare->range()).resolved == settled_range().range);
    REQUIRE(rig.land());
    CHECK(rig.ready(id).arrival.requested == settled_range().range);
  }
}

// ---- A changed choice ----

TEST_CASE("a new catalog fetches again only for another request",
          "[app][compare_fetch]") {
  Rig rig{answer};
  const bool seeded = GENERATE(false, true);
  CAPTURE(seeded);
  if (seeded) {
    rig.select(pensacola());
    REQUIRE(rig.settle());
  }
  const MemberId id = rig.landed(pensacola());
  // Details asks no more: what is sent from here on is the set's.
  rig.selection.clear();
  rig.turn();
  const std::size_t before = rig.sent();
  const int changes = rig.changes[id];

  SECTION("a datum more in the menu") {
    install_pensacola(rig, R"({"observed": ["six_minute", "hourly"],
        "predictions": "any_interval",
        "datums_offered": ["MHHW", "MSL", "MLLW", "NAVD88", "STND"],
        "datums": {"MHHW": 0.195, "MLLW": -0.188, "NAVD88": -0.09}})");
    rig.time.advance(10min);
    CHECK(rig.changes[id] == changes);
    CHECK(rig.sent() == before);
  }
  SECTION("no predictions any more") {
    install_pensacola(rig, R"({"observed": ["six_minute"],
        "datums_offered": ["MLLW"], "datums": {"MLLW": -0.188}})");
    CHECK(rig.kind(id) == MemberRowKind::ready);
    rig.turn();
    CHECK(rig.kind(id) == MemberRowKind::loading);
    REQUIRE(rig.land());
    CHECK(rig.sent() == before + 1);
    CHECK(rig.ready(id).shown->series().series.size() == 1);
  }
  CHECK_FALSE(rig.told_inside_set);
}

TEST_CASE("an answer to the request before the choice changed is dropped",
          "[app][compare_fetch]") {
  Rig rig{hang};
  const MemberId id = rig.add(pensacola());
  rig.turn();
  REQUIRE(mov::test::drive_until([&] { return rig.sent() == 1; }, 10s));
  const HttpRequest old = rig.fake.log->requests.front();
  install_pensacola(rig, R"({"observed": ["six_minute"],
      "datums_offered": ["MSL"], "datums": {}})");
  rig.turn();
  REQUIRE(mov::test::drive_until(
      [&] {
        return rig.sent() == 2 and
               rig.fake.log->count(FakeLog::Kind::aborted) == 1;
      },
      10s));
  CHECK_FALSE(rig.fake.transport->complete(old.url.toString(), answer(old)));
  const HttpRequest latest = rig.fake.log->requests.back();
  CHECK(latest.url.toString().contains(QStringLiteral("MSL")));
  REQUIRE(rig.fake.transport->complete(QString{}, answer(latest)));
  REQUIRE(rig.land());
  CHECK(rig.ready(id).shown->series().series.size() == 1);
}

// ---- Cancel ----

TEST_CASE("cancel ends a member's fetch, and nothing else",
          "[app][compare_fetch]") {
  Rig rig{hang};
  const MemberId a = rig.add(pensacola());
  const MemberId b = rig.add(river());
  SECTION("before it starts") {
    rig.compare->cancel(a);
    CHECK(rig.kind(a) == MemberRowKind::cancelled);
    rig.turn();
    CHECK(rig.kind(a) == MemberRowKind::cancelled);
    REQUIRE(mov::test::drive_until([&] { return rig.sent() == 1; }, 10s));
    CHECK_FALSE(is_coops(rig.fake.log->requests.front()));
  }
  SECTION("while it loads") {
    rig.turn();
    REQUIRE(mov::test::drive_until([&] { return rig.sent() >= 2; }, 10s));
    rig.compare->cancel(a);
    CHECK(rig.kind(a) == MemberRowKind::cancelled);
  }
  CHECK(rig.kind(b) == MemberRowKind::loading);
  // Again from the start.
  rig.compare->retry(a);
  CHECK(rig.kind(a) == MemberRowKind::loading);
  rig.turn();
  REQUIRE(mov::test::drive_until([&] { return rig.fake.log->live == 2; }, 10s));
  rig.set.remove(a);
  rig.set.remove(b);
  CHECK(rig.idle());
}

TEST_CASE("cancel leaves data that came, and one that left",
          "[app][compare_fetch]") {
  Rig rig{answer};
  const MemberId id = rig.landed(pensacola());
  rig.compare->cancel(id);
  CHECK(rig.kind(id) == MemberRowKind::ready);
  rig.set.remove(id);
  rig.compare->cancel(id);
  rig.compare->retry(id);
  rig.compare->refresh();
  rig.time.advance(1s);
  CHECK(rig.compare->state(id) == nullptr);
}

// ---- Displays ----

TEST_CASE("units and zone show the series held again, and fetch nothing",
          "[app][compare_fetch]") {
  GlobalPool pool{1};
  Rig rig{answer};
  const MemberId gauge = rig.landed(pensacola());
  const MemberId site = rig.landed(river());
  const std::size_t before = rig.sent();
  const Ready metric = rig.ready(gauge);
  // The old display stays until the new one is made. With the pool free that
  // can be before chooseUnits() returns.
  pool.hold(1);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 10s));
  rig.display.chooseUnits(1);
  CHECK(rig.ready(gauge).shown == metric.shown);
  pool.release();
  const auto all_current = [&] {
    return rig.ready(gauge).inputs == rig.inputs() and
           rig.ready(site).inputs == rig.inputs();
  };
  REQUIRE(mov::test::drive_until(all_current, 30s));
  const Ready english = rig.ready(gauge);
  CHECK(english.shown->text().unit_line == QStringLiteral("ft above MLLW"));
  CHECK(english.arrival.raw == metric.arrival.raw);
  // A zone alone words the same series.
  rig.set_zone("UTC");
  REQUIRE(mov::test::drive_until(all_current, 30s));
  CHECK(rig.ready(gauge).shown->shared() == english.shown->shared());
  CHECK(rig.sent() == before);
}

TEST_CASE("at most two displays are made at once", "[app][compare_fetch]") {
  GlobalPool pool{4};
  Rig rig{any_buoy};
  std::vector<MemberId> all;
  for (const int n : {1, 2, 3}) {
    all.push_back(rig.landed(buoy(n)));
  }
  all.push_back(rig.landed(pensacola()));
  pool.hold(4);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 4; }, 10s));
  rig.display.chooseUnits(1);
  CHECK(rig.compare->displays_running() == CompareFetch::max_displays);
  // Superseded ones count until they are done, however often it changes.
  rig.display.chooseUnits(0);
  CHECK(rig.compare->displays_running() == CompareFetch::max_displays);
  rig.display.chooseUnits(1);
  CHECK(rig.compare->displays_running() == CompareFetch::max_displays);
  std::size_t most = 0;
  QObject::connect(
      rig.compare.get(), &CompareFetch::stateChanged, &rig.context,
      [&] { most = std::max(most, rig.compare->displays_running()); });
  pool.release();
  REQUIRE(mov::test::drive_until(
      [&] {
        return std::ranges::all_of(all, [&](MemberId id) {
          return rig.ready(id).inputs.choice == rig.inputs().choice;
        });
      },
      30s));
  CHECK(most <= CompareFetch::max_displays);
  REQUIRE(mov::test::drive_until(
      [&] { return rig.compare->displays_running() == 0; }, 30s));
}

TEST_CASE("units put back drop the display under way", "[app][compare_fetch]") {
  GlobalPool pool{1};
  Rig rig{answer};
  const MemberId id = rig.landed(pensacola());
  const Ready shown = rig.ready(id);
  pool.hold(1);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 10s));
  rig.display.chooseUnits(1);
  rig.display.chooseUnits(0);
  const int changes = rig.changes[id];
  pool.release();
  REQUIRE(mov::test::drive_until(
      [&] { return rig.compare->displays_running() == 0; }, 30s));
  CHECK(rig.ready(id).shown == shown.shown);
  CHECK(rig.changes[id] == changes);
}

TEST_CASE("a zone changed while a display is made is in the display",
          "[app][compare_fetch]") {
  GlobalPool pool{1};
  Rig rig{answer};
  const MemberId id = rig.landed(pensacola());
  pool.hold(1);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 10s));
  rig.display.chooseUnits(1);
  rig.set_zone("UTC");
  // The series are on their way: nothing more is derived.
  CHECK(rig.compare->displays_running() == 1);
  pool.release();
  REQUIRE(mov::test::drive_until(
      [&] { return rig.compare->displays_running() == 0; }, 30s));
  CHECK(rig.ready(id).inputs == rig.inputs());
}

// ---- Leaving ----

TEST_CASE("a member that leaves cancels its requests", "[app][compare_fetch]") {
  Rig rig{hang};
  std::vector<MemberId> all{rig.add(pensacola()), rig.add(river()),
                            rig.add(buoy(1))};
  rig.turn();
  REQUIRE(mov::test::drive_until([&] { return rig.fake.log->live >= 3; }, 10s));
  CHECK(Network::live_jobs() == 3);
  const auto loading = [&] {
    return std::ranges::count_if(
        rig.compare->findChildren<mov::app::StationFetch*>(),
        [](const auto* fetch) { return fetch->loading(); });
  };
  CHECK(loading() == 3);
  rig.set.remove(all[1]);
  CHECK(loading() == 2);  // at once: only the deletion waits for a turn
  REQUIRE(
      mov::test::drive_until([&] { return Network::live_jobs() == 2; }, 10s));
  CHECK(rig.kind(all[0]) == MemberRowKind::loading);
  CHECK(rig.compare->state(all[1]) == nullptr);
  rig.set.remove(all[0]);
  rig.set.remove(all[2]);
  CHECK(rig.idle());
  CHECK(rig.time.active_timers() == 0);
}

TEST_CASE("a station taken out and put back gets nothing of its last stay",
          "[app][compare_fetch]") {
  GlobalPool pool{1};
  Rig rig{answer};
  const MemberId first = rig.landed(pensacola());
  pool.hold(1);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 10s));
  rig.display.chooseUnits(1);
  REQUIRE(rig.compare->displays_running() == 1);
  rig.set.remove(first);
  const int changes = rig.changes[first];
  const MemberId second = rig.add(pensacola());
  CHECK(second != first);
  pool.release();
  REQUIRE(mov::test::drive_until(
      [&] { return rig.compare->displays_running() == 0; }, 30s));
  CHECK(rig.kind(second) == MemberRowKind::loading);
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.kind(second) == MemberRowKind::ready);
  CHECK(rig.changes[first] == changes);
}

TEST_CASE("a member can be taken out as it is told of",
          "[app][compare_fetch]") {
  // At its first progress, and as its data land.
  const MemberRowKind at = GENERATE(
      MemberRowKind::loading, MemberRowKind::ready, MemberRowKind::failed);
  CAPTURE(static_cast<int>(at));
  Rig rig{[at](const HttpRequest& r) {
    return at == MemberRowKind::failed ? json("nothing here", 404) : answer(r);
  }};
  bool taken = false;
  QObject::connect(rig.compare.get(), &CompareFetch::stateChanged, &rig.context,
                   [&](MemberId id) {
                     if (rig.kind(id) == at) {
                       rig.set.remove(id);
                       taken = true;
                     }
                   });
  rig.add(pensacola());
  rig.turn();
  REQUIRE(mov::test::drive_until([&] { return taken; }, 30s));
  CHECK(rig.idle());
  CHECK_FALSE(rig.compare->range());
}

TEST_CASE("everyone can be taken out as the range is told of",
          "[app][compare_fetch]") {
  Rig rig{answer};
  rig.add(pensacola());
  rig.add(buoy(1));
  QObject::connect(
      rig.compare.get(), &CompareFetch::rangeChanged, &rig.context, [&] {
        for (const auto& member : CompareSet::Members{rig.set.members()}) {
          if (member) {
            rig.set.remove(member->id);
          }
        }
      });
  rig.turn();
  CHECK_FALSE(rig.compare->range());
  CHECK(rig.sent() == 0);
  CHECK(rig.idle());
}

// ---- The request gate ----

TEST_CASE("six members stay within the request gate", "[app][compare_fetch]") {
  Rig rig{[](const HttpRequest& r) {
    FakeResponse response = any_buoy(r);
    response.when = 5ms;
    return response;
  }};
  for (const int n : {1, 2, 3, 4}) {
    rig.add(buoy(n));
  }
  rig.add(pensacola());
  rig.add(panama_city());
  rig.turn();
  REQUIRE(rig.land());
  // Another range for all six: one batch more, through the same gate.
  rig.compare->set_range(settled_range());
  rig.time.advance(CompareFetch::range_settle);
  REQUIRE(rig.land());
  // The most requests of `host` in flight at once.
  const auto most_at = [&rig](const QString& host) {
    int live = 0;
    int most = 0;
    for (const auto& event : rig.fake.log->events) {
      if (event.url.contains(host)) {
        live += event.kind == FakeLog::Kind::started ? 1 : -1;
        most = std::max(most, live);
      }
    }
    return most;
  };
  CHECK(most_at(QStringLiteral("ndbc")) == 1);
  const int gauges = most_at(QStringLiteral("tidesandcurrents"));
  CHECK(gauges >= 1);
  CHECK(gauges <= 2);
}

// ---- Stress ----

namespace {

[[nodiscard]] unsigned stress_seed() {
  if (const auto text = mov::test::env("MOV_STRESS_SEED")) {
    return static_cast<unsigned>(std::stoul(*text));
  }
  return std::random_device{}();
}

}  // namespace

TEST_CASE("compared stations come and go at random points",
          "[.][stress][app][compare_fetch]") {
  // Members added, removed, retried and cancelled, the range, the units and
  // the zone changed, 0 to 40 ms apart and from the members' own signals, some
  // with the clock moved past the stall timeout. Half of the requests are
  // cache hits (the range goes between a settled one and the last day). At the
  // end every member is asked again and has its station's data in the inputs
  // of the moment, and nothing is left.
  const unsigned seed = stress_seed();
  INFO("MOV_STRESS_SEED=" << seed);
  auto delays = std::make_shared<std::mt19937>(seed + 1);
  Rig rig{[delays](const HttpRequest& r) {
    FakeResponse response = any_buoy(r);
    response.when = std::chrono::milliseconds{
        std::uniform_int_distribution<int>{0, 2}(*delays)};
    return response;
  }};
  std::mt19937 rng{seed};
  const auto pick = [&rng](int below) {
    return std::uniform_int_distribution<int>{0, below - 1}(rng);
  };
  const std::vector<view::StationRef> stations{
      pensacola(), panama_city(),
      river(),     buoy(1),
      buoy(2),     buoy(3),
      buoy(4),     ref<mov::test::app::Usgs>("USGS-01646501")};
  const auto some_member = [&]() -> std::optional<MemberId> {
    std::vector<MemberId> here;
    for (const auto& member : rig.set.members()) {
      if (member) {
        here.push_back(member->id);
      }
    }
    return here.empty() ? std::nullopt
                        : std::optional{here[static_cast<std::size_t>(
                              pick(static_cast<int>(here.size())))]};
  };
  std::size_t landed = 0;
  std::set<MemberId> gone;
  std::vector<std::string> violations;
  const auto expect = [&](bool holds, std::string_view what) {
    if (not holds) {
      violations.emplace_back(what);
    }
  };
  QObject::connect(&rig.set, &CompareSet::removed, &rig.context,
                   [&](const Member& member) { gone.insert(member.id); });

  // What an action does; `inside` one of the fetch's signals or not.
  const auto act = [&](int what) {
    const auto id = some_member();
    switch (what) {
      case 0:
      case 1:
      case 2:
      case 3:
      case 4:
        rig.set.toggle(stations[static_cast<std::size_t>(
            pick(static_cast<int>(stations.size())))]);
        break;
      case 5:
      case 6:
        if (id) {
          rig.set.remove(*id);
        }
        break;
      case 7:
      case 8:
        if (id) {
          rig.compare->retry(*id);
        }
        break;
      case 9:
        if (id) {
          rig.compare->cancel(*id);
        }
        break;
      case 10:
        rig.compare->set_range(pick(2) == 0
                                   ? core::QueryRange{settled_range()}
                                   : core::QueryRange{view::default_range});
        break;
      case 11:
        rig.compare->refresh();
        break;
      case 12:
      case 13:
        rig.display.chooseUnits(pick(2));
        break;
      default:
        rig.set_zone(pick(2) == 0 ? "UTC" : "America/Chicago");
        break;
    }
  };
  int inside = 0;
  QObject::connect(
      rig.compare.get(), &CompareFetch::stateChanged, &rig.context,
      [&](MemberId id) {
        expect(not gone.contains(id), "told of a member that left");
        expect(rig.compare->displays_running() <= CompareFetch::max_displays,
               "too many displays at once");
        const MemberState* const state = rig.compare->state(id);
        const Member* const member = rig.set.find(id);
        expect(state != nullptr and member != nullptr, "no such member");
        if (state == nullptr or member == nullptr) {
          return;
        }
        if (const auto* const ready = std::get_if<Ready>(state)) {
          ++landed;
          expect(ready->arrival.station == view::station_of(member->choice),
                 "another station's data");
          expect(ready->inputs == mov::app::display_inputs(
                                      rig.display.choice(),
                                      view::station_choice(member->choice)),
                 "a display of other inputs");
          expect(rig.compare->range() and
                     ready->arrival.requested == rig.compare->range()->resolved,
                 "data of another range");
        }
        // One in six acts from here, but not without end.
        if (inside < 2 and pick(6) == 0) {
          ++inside;
          act(pick(15));
          --inside;
        }
      });

  int actions = 0;
  bool acting = true;
  int stalls = 0;
  QTimer timer;
  timer.setSingleShot(true);
  QObject::connect(&timer, &QTimer::timeout, &rig.context, [&] {
    act(pick(15));
    if (stalls < 5 and pick(60) == 0) {
      ++stalls;
      rig.time.advance(mov::app::StationFetch::stall_timeout);
    } else {
      // Mostly just the turn; now and then the range settles.
      rig.time.advance(pick(4) == 0 ? CompareFetch::range_settle : 0ms);
    }
    ++actions;
    acting = actions < 500 or landed < 40;
    if (acting) {
      timer.start(std::chrono::milliseconds{pick(actions < 500 ? 40 : 200)});
    }
  });
  timer.start(0);
  const bool reached = mov::test::drive_until([&] { return not acting; }, 90s);
  timer.stop();
  INFO("actions " << actions << ", landed " << landed);
  REQUIRE(reached);
  inside = 2;  // no more acts from the signals
  rig.time.advance(CompareFetch::range_settle);
  CHECK(rig.land());
  for (const auto& member : rig.set.members()) {
    if (member) {
      rig.compare->retry(member->id);
    }
  }
  rig.turn();
  REQUIRE(rig.land());
  REQUIRE(mov::test::drive_until(
      [&] { return rig.compare->displays_running() == 0; }, 30s));
  for (const auto& member : rig.set.members()) {
    if (member) {
      CHECK(std::holds_alternative<Ready>(rig.state(member->id)));
    }
  }
  WARN("actions " << actions << ", members " << gone.size() << ", landed "
                  << landed << ", stalls " << stalls << ", sent "
                  << rig.sent());
  for (const auto& member : CompareSet::Members{rig.set.members()}) {
    if (member) {
      rig.set.remove(member->id);
    }
  }
  CHECK(rig.idle());
  CHECK_FALSE(rig.told_inside_set);
  for (const std::string& violation : violations) {
    FAIL_CHECK(violation);
  }
}
