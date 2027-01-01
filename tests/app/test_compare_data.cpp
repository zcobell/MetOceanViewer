// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The data of the compare set's members (mov/app/compare_data.hpp;
// docs/chart-design.md §6.3): when members start, and that nothing is told
// while the set tells; the range, resolved once and settled before it is
// fetched; the seed from Details; what a row shows; a changed choice; Retry
// and Cancel; displays, two at a time; members that leave; project stations,
// from memory; the request gate; and a hidden [stress] case (ctest
// mov_app_compare_data_stress; MOV_STRESS_SEED replays the actions).

#include <QObject>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <catch2/catch_approx.hpp>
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
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "compare_data_rig.hpp"
#include "details_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/compare_undo.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/core/windows.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/retry.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/env.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/time_range_strings.hpp"
#include "mov/view/chart_span.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/range_preset.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"
#include "run_pair_support.hpp"
#include "saved_answer_support.hpp"

namespace {

using mov::app::asked_of;
using mov::app::can_cancel;
using mov::app::can_retry;
using mov::app::Cancelled;
using mov::app::CompareData;
using mov::app::CompareRange;
using mov::app::CompareSet;
using mov::app::Displaying;
using mov::app::Drawn;
using mov::app::Elsewhere;
using mov::app::Failed;
using mov::app::FetchedArrival;
using mov::app::Fetching;
using mov::app::instants_of;
using mov::app::Member;
using mov::app::MemberId;
using mov::app::MemberStanding;
using mov::app::MemberState;
using mov::app::NotOffered;
using mov::app::NoValues;
using mov::app::Ready;
using mov::app::SettledRange;
using mov::app::SettlingRange;
using mov::app::SharedAnswer;
using mov::app::Stalled;
using mov::app::standing;
using mov::app::Waiting;
using mov::providers::Network;
using mov::test::GlobalPool;
using mov::test::must;
using mov::test::app::answered;
using mov::test::app::catalog_of;
using mov::test::app::catalog_text;
using mov::test::app::Coops;
using mov::test::app::layer_of;
using mov::test::app::Ndbc;
using mov::test::app::pensacola;
using mov::test::app::ref;
using mov::test::app::river;
using mov::test::app::saved_buoy;
using mov::test::app::saved_pensacola;
using mov::test::app::saved_river;
using mov::test::app::test_now;
using mov::test::providers::answer;
using mov::test::providers::any_buoy;
using mov::test::providers::FakeLog;
using mov::test::providers::FakeResponse;
using mov::test::providers::hang;
using mov::test::providers::HttpRequest;
using mov::test::providers::is_coops;
using mov::test::providers::json;
using mov::view::SeriesMeasure;
namespace core = mov::core;
namespace fetch = mov::fetch;
namespace view = mov::view;
using namespace std::chrono_literals;

const auto panama_city = [] { return ref<Coops>("8729108"); };
/// Buoys 42001, 42002, ...: any_buoy() answers for each.
const auto buoy = [](int n) { return ref<Ndbc>(std::to_string(42000 + n)); };

[[nodiscard]] core::Between between(core::Time begin, core::Time end) {
  return {.range = mov::test::providers::span(begin, end)};
}

/// Ended 3 h before now: cached once fetched (test_station_fetch.cpp).
[[nodiscard]] core::Between settled_range() {
  return between(test_now() - 27h, test_now() - 3h);
}

using mov::test::app::project_station;
using Rig = mov::test::app::CompareDataRig;

/// A CO-OPS catalog of Pensacola alone, with `capabilities`.
void install_pensacola(Rig& rig, std::string_view capabilities) {
  rig.layers.install<Coops>(layer_of<Coops>(catalog_of<Coops>(catalog_text(
      "noaa_coops",
      std::format(
          R"({{"id": "8729840", "name": "Pensacola", "lon": -87.2112, "lat": 30.4044, "coops": {}}})",
          capabilities)))));
}

/// A range that fits no Time.
[[nodiscard]] core::QueryRange endless_range() {
  const core::QueryRange endless = core::Latest{
      .span = must(core::WindowSpan::make(std::chrono::milliseconds::max()))};
  REQUIRE(not core::range_at(endless, test_now()));
  return endless;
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

TEST_CASE("a member waits at once, and starts on the next turn",
          "[app][compare_data]") {
  Rig rig{answer};
  const MemberId id = rig.add(pensacola());
  CHECK(rig.shows<Waiting>(id));
  CHECK(rig.changes.empty());
  CHECK(rig.compare->range() == nullptr);
  CHECK(rig.sent() == 0);
  rig.turn();
  CHECK(rig.shows<Fetching>(id));
  const core::QueryRange asked = rig.query.request().range;
  CHECK(rig.range() ==
        CompareRange{SettledRange{.asked = asked,
                                  .at = core::range_at(asked, test_now())}});
  REQUIRE(rig.land());
  CHECK(rig.shows<Drawn>(id));
  const Ready ready = rig.ready(id);
  CHECK(station_of(ready.arrival) == pensacola());
  CHECK(requested_of(ready.arrival) == instants_of(rig.range()));
  CHECK(ready.shown->series().series.size() == 3);
  CHECK_FALSE(rig.told_inside_set);
}

TEST_CASE("state() and range() say what the set says, whoever asks first",
          "[app][compare_data]") {
  Rig rig{answer};
  // Connected before the fetches: the set tells it first.
  std::unique_ptr<CompareData> late;
  std::size_t heard = 0;
  const auto agrees = [&] {
    ++heard;
    bool any = false;
    for (const auto& member : rig.set.members()) {
      any = any or member.has_value();
      CHECK((not member or late->state(member->id) != nullptr));
    }
    CHECK((any or late->range() == nullptr));
  };
  QObject::connect(&rig.set, &CompareSet::added, &rig.context,
                   [&](const Member& member) {
                     const MemberState* const s = late->state(member.id);
                     REQUIRE(s != nullptr);
                     CHECK(std::holds_alternative<Waiting>(*s));
                     agrees();
                   });
  QObject::connect(&rig.set, &CompareSet::removed, &rig.context,
                   [&](const Member& member) {
                     CHECK(late->state(member.id) == nullptr);
                     agrees();
                   });
  late = rig.make();
  // Two of one layer: it takes both, and tells of them one after the other.
  const MemberId a = rig.add(pensacola());
  const MemberId b = rig.add(panama_city());
  const MemberId c = rig.add(buoy(1));
  rig.turn();
  CHECK(late->range() != nullptr);
  rig.set.remove(a);
  CHECK(late->state(a) == nullptr);
  rig.set.remove(b);
  CHECK(late->range() != nullptr);
  rig.set.remove(c);
  CHECK(late->range() == nullptr);
  CHECK(heard == 6);
}

TEST_CASE("a turn starts nothing for a set or a range it has just told away",
          "[app][compare_data]") {
  Rig rig{answer};
  const MemberId first = rig.add(pensacola());
  std::optional<MemberId> second;
  bool once = false;
  SECTION("the set emptied and filled again from the first rangeChanged") {
    QObject::connect(rig.compare.get(), &CompareData::rangeChanged,
                     &rig.context, [&] {
                       if (not std::exchange(once, true)) {
                         rig.set.remove(first);
                         second = rig.add(panama_city());
                       }
                     });
    REQUIRE(rig.time.fire_one());
    const MemberId here = must(second);
    // That member's turn is still to come, and brings its range.
    CHECK(rig.compare->range() == nullptr);
    CHECK(rig.shows<Waiting>(here));
    CHECK(rig.compare->findChildren<mov::app::StationFetch*>().size() == 2);
    REQUIRE(rig.time.fire_one());
    CHECK(rig.compare->range() != nullptr);
    REQUIRE(rig.land());
    CHECK(rig.fetched(here).requested == instants_of(rig.range()));
  }
  SECTION("another range asked for from the first rangeChanged") {
    QObject::connect(rig.compare.get(), &CompareData::rangeChanged,
                     &rig.context, [&] {
                       if (not std::exchange(once, true)) {
                         rig.compare->set_range(settled_range());
                       }
                     });
    REQUIRE(rig.time.fire_one());
    CHECK(std::holds_alternative<SettlingRange>(rig.range()));
    CHECK(rig.shows<Waiting>(first));
    rig.turn();
    CHECK(rig.shows<Waiting>(first));
    rig.time.advance(CompareData::range_settle);
    REQUIRE(rig.land());
    CHECK(rig.fetched(first).requested == settled_range().range);
    CHECK(coops_dates(rig).size() == 1);
  }
  SECTION("another range asked for as the first member is told of") {
    rig.add(panama_city());
    QObject::connect(rig.compare.get(), &CompareData::stateChanged,
                     &rig.context, [&](MemberId) {
                       if (not std::exchange(once, true)) {
                         rig.compare->set_range(settled_range());
                       }
                     });
    REQUIRE(rig.time.fire_one());
    const auto waiting =
        std::ranges::count_if(rig.set.members(), [&](const auto& m) {
          return m and rig.template shows<Waiting>(m->id);
        });
    CHECK(waiting == 1);  // the second was not started over the old range
    rig.time.advance(CompareData::range_settle);
    REQUIRE(rig.land());
  }
  CHECK_FALSE(rig.told_inside_set);
}

TEST_CASE("members there before their fetches are fetched",
          "[app][compare_data]") {
  Rig rig{answer};
  const MemberId id = rig.add(pensacola());
  rig.compare.reset();
  rig.compare = rig.make();
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.shows<Drawn>(id));
}

TEST_CASE("nothing lands while the set tells, not even a cache hit",
          "[app][compare_data]") {
  Rig rig{answer};
  rig.query.setCustomRange(
      settled_range().range.begin().time_since_epoch().count(),
      settled_range().range.end().time_since_epoch().count());
  rig.set.remove(rig.landed(pensacola()));
  const std::size_t sent = rig.sent();
  // A listener that takes out what has landed: the set ends the process when
  // it is told so from inside one of its signals.
  std::vector<MemberId> taken;
  QObject::connect(rig.compare.get(), &CompareData::stateChanged, &rig.context,
                   [&](MemberId id) {
                     if (not rig.on_its_way(id)) {
                       rig.set.remove(id);
                       taken.push_back(id);
                     }
                   });
  const MemberId hit = rig.add(pensacola());
  const MemberId project = rig.add(project_station(rig));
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
          "[app][compare_data]") {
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
  CHECK(rig.shows<Drawn>(good));
  CHECK(rig.shows<Drawn>(site));
  REQUIRE(rig.shows<Failed>(bad));
  CHECK(can_retry(rig.state(bad)));

  // Ten minutes later: the same instants, and nobody else.
  broken = false;
  rig.time.advance(10min);
  const int good_changes = rig.changes[good];
  const std::size_t before = rig.sent();
  const auto dates = coops_dates(rig);
  rig.compare->retry(bad);
  CHECK(rig.on_its_way(bad));
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.shows<Drawn>(bad));
  CHECK(rig.sent() == before + 1);
  CHECK(coops_dates(rig, before) == dates);
  CHECK(rig.changes[good] == good_changes);
}

TEST_CASE("a USGS member adopts its site's series, then has its data",
          "[app][compare_data]") {
  Rig rig{answer};
  const MemberId id = rig.landed(river());
  CHECK(rig.shows<Drawn>(id));
  const Member* const member = rig.set.find(id);
  REQUIRE(member != nullptr);
  const auto* const site = std::get_if<view::UsgsChoice>(&member->choice);
  REQUIRE(site != nullptr);
  CHECK(std::holds_alternative<view::UsgsSeriesMenu>(site->series));
  CHECK(rig.fetched(id).request.station ==
        view::station_choice(member->choice));
}

// ---- What a row shows ----

TEST_CASE("a member has values of the measure, sits out, or is empty",
          "[app][compare_data]") {
  Rig rig{[](const HttpRequest& r) {
    if (r.url.toString().contains(QStringLiteral("42002"))) {
      return json("Not Found", 404);
    }
    return any_buoy(r);
  }};
  const MemberId gauge = rig.landed(pensacola());
  const MemberId waves = rig.landed(buoy(1));
  const MemberId nothing = rig.landed(buoy(2));
  CHECK(rig.shows<Drawn>(gauge, SeriesMeasure::observed));
  CHECK(rig.shows<Drawn>(gauge, SeriesMeasure::predicted));
  CHECK(rig.shows<Drawn>(gauge, SeriesMeasure::residual));
  CHECK(rig.shows<Drawn>(waves, SeriesMeasure::observed));
  CHECK(rig.shows<view::SitsOut>(waves, SeriesMeasure::predicted));
  CHECK(rig.shows<view::SitsOut>(waves, SeriesMeasure::residual));
  // The station answered that it has nothing: no failure to read about, but
  // it can be asked again, as in Details.
  for (const SeriesMeasure m :
       {SeriesMeasure::observed, SeriesMeasure::predicted,
        SeriesMeasure::residual}) {
    CHECK(rig.shows<NoValues>(nothing, m));
  }
  CHECK(can_retry(rig.state(nothing)));
  CHECK_FALSE(can_retry(rig.state(waves)));
}

TEST_CASE("a member goes through its states, and a row says them",
          "[app][compare_data]") {
  Rig rig{answer};
  std::vector<std::size_t> seen;
  QObject::connect(rig.compare.get(), &CompareData::stateChanged, &rig.context,
                   [&](MemberId id) {
                     const std::size_t now = rig.state(id).index();
                     if (seen.empty() or seen.back() != now) {
                       seen.push_back(now);
                     }
                   });
  const MemberId id = rig.landed(pensacola());
  CHECK(seen == std::vector{MemberState{Fetching{}}.index(),
                            MemberState{Displaying{}}.index(),
                            rig.state(id).index()});
  CHECK(rig.shows<Drawn>(id));
}

TEST_CASE("a comparison covers the set's range once a member is fetched",
          "[app][compare_data]") {
  Rig rig{answer};
  CHECK_FALSE(rig.compare->covered());
  rig.landed(project_station(rig));
  // All the data there are.
  CHECK_FALSE(rig.compare->covered());
  const MemberId gauge = rig.landed(pensacola());
  CHECK(rig.compare->covered() == instants_of(rig.range()));
  CHECK(rig.compare->covered());
  rig.set.remove(gauge);
  CHECK_FALSE(rig.compare->covered());
}

TEST_CASE("a member with no value in the set's range is elsewhere",
          "[app][compare_data]") {
  // A file's data are the whole file's. Here a gauge's stand for them, asked
  // for its row in ranges that it was not fetched over.
  Rig rig{answer};
  const auto id = rig.landed(pensacola());
  const MemberState state = rig.state(id);
  const auto drawn = std::get<Drawn>(
      must(rig.compare->standing_of(id, SeriesMeasure::observed)));
  const auto values = must(view::values_span(drawn.series->plot()));
  const auto in = [&](core::Time begin, core::Time end) {
    return standing(state, SeriesMeasure::observed, between(begin, end).range);
  };
  const MemberStanding before = in(values.begin() - 48h, values.begin());
  REQUIRE(std::holds_alternative<Elsewhere>(before));
  CHECK(std::get<Elsewhere>(before).values == values);
  CHECK(
      std::holds_alternative<Elsewhere>(in(values.end(), values.end() + 24h)));
  // One value is enough.
  CHECK(std::holds_alternative<Drawn>(
      in(values.begin() - 48h, values.begin() + 1ms)));
  // A range that fits no Time leaves nothing outside.
  CHECK(std::holds_alternative<Drawn>(
      standing(state, SeriesMeasure::observed, std::nullopt)));
  // Not to be asked of a station that has left.
  rig.set.remove(id);
  CHECK_FALSE(rig.compare->standing_of(id, SeriesMeasure::observed));
}

TEST_CASE("a row says each state it does not draw as it is",
          "[app][compare_data]") {
  const mov::app::FetchProgress progress{
      .step = {}, .units = fetch::Units{.done = 1, .total = 3}};
  const auto as_is = []<class S>(const S& state) {
    const mov::app::MemberStanding shown = standing(
        MemberState{state}, SeriesMeasure::observed, settled_range().range);
    const auto* const same = std::get_if<S>(&shown);
    return same != nullptr and *same == state;
  };
  CHECK(as_is(Waiting{}));
  CHECK(as_is(Fetching{.progress = progress}));
  CHECK(as_is(Displaying{}));
  CHECK(as_is(NotOffered{.problem = core::RangeOutOfBounds{}}));
  CHECK(as_is(mov::app::Unlisted{
      .station = {.station = std::get<view::CatalogRef<Coops>>(pensacola()).id,
                  .reason = view::UnlistedReason::not_in_catalog,
                  .wish = std::nullopt}}));
  CHECK(as_is(Stalled{}));
  CHECK(as_is(Cancelled{}));
  CHECK(as_is(
      Failed{.failure = {.error = fetch::TaskFailed{}, .unit = std::nullopt}}));
}

// ---- The range ----

TEST_CASE("the range is resolved once, for whoever joins",
          "[app][compare_data]") {
  Rig rig{answer};
  rig.landed(pensacola());
  const CompareRange range = rig.range();
  rig.time.advance(2h);
  const MemberId later = rig.landed(panama_city());
  CHECK(rig.range() == range);
  CHECK(rig.fetched(later).requested == instants_of(range));
  CHECK(coops_dates(rig).size() == 1);
  // The Query's range is Details', not the set's.
  rig.query.setCustomRange(
      settled_range().range.begin().time_since_epoch().count(),
      settled_range().range.end().time_since_epoch().count());
  rig.time.advance(1min);
  CHECK(rig.range() == range);
}

TEST_CASE("an empty set has no range; its next member takes the Query's",
          "[app][compare_data]") {
  Rig rig{answer};
  rig.set.remove(rig.landed(pensacola()));
  CHECK(rig.compare->range() == nullptr);
  rig.compare->set_range(settled_range());
  CHECK(rig.compare->range() == nullptr);
  rig.time.advance(1h);
  rig.landed(pensacola());
  CHECK(instants_of(rig.range()) ==
        core::range_at(rig.query.request().range, test_now() + 1h));
}

TEST_CASE("a dragged range is fetched once, when it has settled",
          "[app][compare_data]") {
  Rig rig{any_buoy};
  const MemberId a = rig.add(pensacola());
  const MemberId b = rig.add(panama_city());
  rig.turn();
  REQUIRE(rig.land());
  const std::size_t before = rig.sent();
  const auto old = instants_of(rig.range());
  // Forty steps, 50 ms apart.
  for (int i = 1; i <= 40; ++i) {
    rig.compare->set_range(
        between(test_now() - 30h - i * 1h, test_now() - 10h));
    rig.time.advance(50ms);
  }
  CHECK(rig.sent() == before);
  CHECK(rig.shows<Drawn>(a));
  // Asked at once, for the field that shows it; fetched later.
  const auto last = between(test_now() - 70h, test_now() - 10h);
  CHECK(asked_of(rig.range()) == core::QueryRange{last});
  CHECK(instants_of(rig.range()) == old);
  // One that joins meanwhile waits too, or it would be asked twice.
  const MemberId c = rig.add(river());
  rig.time.advance(CompareData::range_settle - 51ms);
  CHECK(rig.sent() == before);
  rig.time.advance(1ms);
  CHECK(instants_of(rig.range()) == last.range);
  CHECK(rig.on_its_way(a));
  REQUIRE(rig.land());
  for (const MemberId id : {a, b, c}) {
    CHECK(rig.fetched(id).requested == last.range);
  }
  // Observed and predicted of one, predicted of the other: once.
  const auto& sent = rig.fake.log->requests;
  CHECK(
      std::ranges::count_if(sent.begin() + static_cast<std::ptrdiff_t>(before),
                            sent.end(), is_coops) == 3);
}

TEST_CASE("a range put back is not fetched again", "[app][compare_data]") {
  Rig rig{answer};
  const MemberId id = rig.landed(pensacola());
  const std::size_t before = rig.sent();
  const int changes = rig.changes[id];
  const core::QueryRange asked = asked_of(rig.range());
  const int ranges = rig.ranges;
  rig.compare->set_range(settled_range());
  CHECK(rig.ranges == ranges + 1);  // told at once
  CHECK(std::holds_alternative<SettlingRange>(rig.range()));
  rig.time.advance(100ms);
  rig.compare->set_range(asked);
  CHECK(rig.ranges == ranges + 2);
  rig.time.advance(CompareData::range_settle);
  CHECK(rig.ranges == ranges + 3);  // it is settled now
  CHECK(std::holds_alternative<SettledRange>(rig.range()));
  CHECK(rig.shows<Drawn>(id));
  CHECK(rig.changes[id] == changes);
  CHECK(rig.sent() == before);
}

TEST_CASE("a refresh moves a Latest range on, and leaves a fixed one",
          "[app][compare_data]") {
  Rig rig{answer};
  const MemberId id = rig.landed(pensacola());
  rig.time.advance(1h);
  rig.compare->refresh();
  rig.turn();
  CHECK(rig.on_its_way(id));
  REQUIRE(rig.land());
  CHECK(rig.fetched(id).requested ==
        core::range_at(rig.query.request().range, test_now() + 1h));

  rig.compare->set_range(settled_range());
  rig.time.advance(CompareData::range_settle);
  REQUIRE(rig.land());
  const std::size_t before = rig.sent();
  const CompareRange fixed = rig.range();
  rig.time.advance(1h);
  rig.compare->refresh();
  rig.turn();
  CHECK(rig.shows<Drawn>(id));
  REQUIRE(rig.land());
  CHECK(rig.sent() > before);  // of days long over as well
  CHECK(rig.fetched(id).fetched == rig.time.now());
  CHECK(rig.range() == fixed);
}

TEST_CASE("data that the providers had kept are as old as they are",
          "[app][compare_data]") {
  Rig rig{answer};
  const auto of_days_long_over = [&rig] {
    const MemberId id = rig.landed(pensacola());
    rig.compare->set_range(settled_range());
    rig.time.advance(CompareData::range_settle);
    REQUIRE(rig.land());
    return id;
  };
  const MemberId first = of_days_long_over();
  const core::Time came = rig.fetched(first).fetched;
  rig.set.remove(first);
  rig.time.advance(1h);
  const MemberId again = of_days_long_over();
  CHECK(rig.fetched(again).fetched < came + 1min);
}

namespace {

/// What `id` shows.
[[nodiscard]] std::shared_ptr<const mov::app::Displayed> shown_by(
    const Rig& rig, MemberId id) {
  return rig.ready(id).shown;
}

/// Answers every request that waits until `done`.
[[nodiscard]] bool answer_until(Rig& rig, const auto& done) {
  return mov::test::drive_until(
      [&] {
        std::ignore = rig.fake.transport->complete_all(answer);
        rig.turn();  // a member may start again
        return done();
      },
      30s);
}

}  // namespace

TEST_CASE("the lines stay until a refresh brings the newer ones",
          "[app][compare_data][refresh]") {
  bool late = false;
  Rig rig{[&late](const HttpRequest& r) { return late ? hang(r) : answer(r); }};
  const MemberId gauge = rig.landed(pensacola());
  const MemberId site = rig.landed(river());
  const auto shown = shown_by(rig, gauge);
  const auto of_site = shown_by(rig, site);
  const CompareRange before = rig.range();
  const std::size_t sent = rig.sent();
  CHECK(rig.compare->can_refresh());
  // The range moves with the first of the newer data, not before.
  bool alone = false;
  QObject::connect(rig.compare.get(), &CompareData::rangeChanged, &rig.context,
                   [&] {
                     alone = alone or (shown_by(rig, gauge) == shown and
                                       shown_by(rig, site) == of_site);
                   });
  late = true;
  rig.time.advance(1h);
  rig.compare->refresh();
  CHECK(rig.refreshes<Waiting>(gauge));
  CHECK_FALSE(rig.compare->can_refresh());
  rig.compare->refresh();  // a double click
  rig.turn();
  CHECK(rig.refreshes<Fetching>(gauge));
  CHECK(rig.refreshes<Fetching>(site));
  CHECK(shown_by(rig, gauge) == shown);
  CHECK(rig.range() == before);

  SECTION("both") {
    REQUIRE(answer_until(rig, [&] {
      return not rig.on_its_way(gauge) and not rig.on_its_way(site);
    }));
    CHECK(shown_by(rig, site) != of_site);
    // One fetch for each; the site's list of series is known.
    CHECK(rig.sent() == 2 * sent - 1);
  }
  SECTION("one that joins meanwhile is of the newer ones too") {
    const MemberId joined = rig.add(panama_city());
    rig.turn();
    CHECK(rig.shows<Fetching>(joined));
    REQUIRE(answer_until(rig, [&] {
      return not rig.on_its_way(gauge) and not rig.on_its_way(site) and
             not rig.on_its_way(joined);
    }));
    CHECK(rig.fetched(joined).requested ==
          core::range_at(rig.query.request().range, rig.time.now()));
  }
  SECTION("other units meanwhile, for the lines from before as well") {
    rig.display.chooseUnits(1);
    REQUIRE(mov::test::drive_until(
        [&] { return rig.ready(gauge).inputs == rig.inputs(); }, 30s));
    CHECK(rig.refreshes<Fetching>(gauge));
    REQUIRE(answer_until(rig, [&] { return not rig.on_its_way(gauge); }));
    CHECK(rig.ready(gauge).inputs == rig.inputs());
  }
  CHECK(shown_by(rig, gauge) != shown);
  CHECK(instants_of(rig.range()) ==
        core::range_at(rig.query.request().range, rig.time.now()));
  CHECK(rig.compare->not_refreshed(gauge) == nullptr);
  CHECK_FALSE(alone);
}

TEST_CASE("a refresh in vain keeps the lines and says why",
          "[app][compare_data][refresh]") {
  bool broken = false;
  Rig rig{[&broken](const HttpRequest& r) {
    return broken ? json("no", 403) : answer(r);
  }};
  const MemberId id = rig.landed(pensacola());
  const auto shown = shown_by(rig, id);
  const CompareRange before = rig.range();
  broken = true;
  rig.time.advance(1h);
  rig.compare->refresh();
  rig.turn();
  REQUIRE(rig.land());
  CHECK(shown_by(rig, id) == shown);
  CHECK(rig.range() == before);
  const mov::app::Unanswered* const why = rig.compare->not_refreshed(id);
  REQUIRE(why != nullptr);
  CHECK(std::holds_alternative<Failed>(*why));
  // Its own Retry asks for the days until now as well.
  broken = false;
  REQUIRE(rig.compare->takes_retry(id));
  rig.compare->retry(id);
  CHECK(rig.compare->not_refreshed(id) == nullptr);
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.fetched(id).requested ==
        core::range_at(rig.query.request().range, rig.time.now()));
  CHECK(instants_of(rig.range()) == rig.fetched(id).requested);
}

TEST_CASE("what else is asked during a refresh ends it",
          "[app][compare_data][refresh]") {
  bool late = false;
  Rig rig{[&late](const HttpRequest& r) { return late ? hang(r) : answer(r); }};
  const MemberId id = rig.landed(pensacola());
  const auto shown = shown_by(rig, id);
  const CompareRange before = rig.range();
  late = true;
  rig.time.advance(1h);
  rig.compare->refresh();
  rig.turn();
  REQUIRE(rig.refreshes<Fetching>(id));
  SECTION("Cancel: the line is left as it was") {
    rig.compare->cancel(id);
    CHECK_FALSE(rig.on_its_way(id));
    CHECK(shown_by(rig, id) == shown);
    CHECK(rig.range() == before);
    CHECK(rig.compare->can_refresh());
  }
  SECTION("another range: the line is of no use") {
    rig.compare->set_range(settled_range());
    CHECK(shown_by(rig, id) == shown);
    rig.time.advance(CompareData::range_settle);
    CHECK(rig.shows<Fetching>(id));
    REQUIRE(answer_until(rig, [&] { return not rig.on_its_way(id); }));
    CHECK(rig.fetched(id).requested == settled_range().range);
  }
  SECTION("another datum: so it is") {
    install_pensacola(rig, R"({"observed": ["six_minute"],
      "datums_offered": ["MLLW"], "datums": {"MLLW": -0.188}})");
    rig.turn();
    CHECK(rig.shows<Fetching>(id));
    REQUIRE(answer_until(rig, [&] { return not rig.on_its_way(id); }));
    CHECK(shown_by(rig, id) != shown);
  }
  SECTION("it leaves") {
    rig.set.remove(id);
    CHECK(rig.compare->range() == nullptr);
    CHECK(rig.idle());
  }
}

TEST_CASE("files alone are not refreshed", "[app][compare_data][refresh]") {
  Rig rig{answer};
  CHECK_FALSE(rig.compare->can_refresh());
  const MemberId id = rig.landed(project_station(rig));
  CHECK_FALSE(rig.compare->can_refresh());
  const int changes = rig.changes[id];
  rig.compare->refresh();
  rig.turn();
  CHECK(rig.changes[id] == changes);
}

TEST_CASE("a refresh asks again for what is missing or went on",
          "[app][compare_data]") {
  bool broken = true;
  Rig rig{[&broken](const HttpRequest& r) {
    return broken and is_coops(r) ? json("nothing here", 404) : answer(r);
  }};
  // By the user's word, or by asking for the same range again.
  const bool by_refresh = GENERATE(true, false);
  CAPTURE(by_refresh);
  const auto again = [&] {
    if (by_refresh) {
      rig.compare->refresh();
    } else {
      rig.compare->set_range(asked_of(rig.range()));
      rig.time.advance(CompareData::range_settle);
    }
    rig.turn();
  };
  const MemberId gauge = rig.add(pensacola());
  const MemberId site = rig.add(river());
  rig.turn();
  SECTION("a member that failed, over the same instants") {
    rig.compare->set_range(settled_range());
    rig.time.advance(CompareData::range_settle);
    REQUIRE(rig.land());
    REQUIRE(rig.shows<Failed>(gauge));
    const int site_changes = rig.changes[site];
    const auto to_coops = [&rig] {
      return std::ranges::count_if(rig.fake.log->requests, is_coops);
    };
    const std::size_t before = rig.sent();
    const auto coops_before = to_coops();
    broken = false;
    again();
    CHECK(rig.on_its_way(gauge));
    REQUIRE(rig.land());
    CHECK(rig.shows<Drawn>(gauge));
    CHECK(rig.fetched(gauge).requested == settled_range().range);
    // What is there is asked for again by the user's word alone.
    CHECK((rig.changes[site] == site_changes) == not by_refresh);
    CHECK(to_coops() == coops_before + 2);  // observed and predicted
    CHECK((rig.sent() > before + 2) == by_refresh);
  }
  SECTION("a range that went on after they were fetched") {
    broken = false;
    rig.compare->set_range(between(test_now() - 24h, test_now() + 12h));
    rig.time.advance(CompareData::range_settle);
    REQUIRE(rig.land());
    rig.time.advance(1h);
    const core::Time now = rig.time.now();
    again();
    CHECK(rig.on_its_way(gauge));
    CHECK(rig.on_its_way(site));
    REQUIRE(rig.land());
    CHECK(rig.fetched(gauge).fetched >= now);
    CHECK(rig.fetched(site).fetched >= now);
  }
}

TEST_CASE("a range that fits no time: nothing is asked, and it is said why",
          "[app][compare_data]") {
  Rig rig{answer};
  const MemberId id = rig.landed(pensacola());
  const std::size_t before = rig.sent();
  const core::QueryRange endless = endless_range();
  rig.compare->set_range(endless);
  rig.time.advance(CompareData::range_settle);
  CHECK(asked_of(rig.range()) == endless);
  CHECK(std::holds_alternative<SettledRange>(rig.range()));
  CHECK_FALSE(instants_of(rig.range()));
  CHECK(rig.shows<NotOffered>(id));
  CHECK_FALSE(can_retry(rig.state(id)));
  CHECK(rig.sent() == before);
  // And back.
  rig.compare->set_range(settled_range());
  rig.time.advance(CompareData::range_settle);
  REQUIRE(rig.land());
  CHECK(rig.shows<Drawn>(id));
}

TEST_CASE("a range that settles changes every member before it tells of one",
          "[app][compare_data]") {
  Rig rig{answer};
  const MemberId a = rig.landed(pensacola());
  const MemberId b = rig.landed(panama_city());
  int told = 0;
  const auto all_wait = [&] {
    CHECK(rig.shows<Waiting>(a));
    CHECK(rig.shows<Waiting>(b));
    CHECK(instants_of(rig.range()) == settled_range().range);
  };
  rig.compare->set_range(settled_range());
  const auto on_range = QObject::connect(
      rig.compare.get(), &CompareData::rangeChanged, &rig.context, [&] {
        ++told;
        all_wait();
      });
  const auto on_state =
      QObject::connect(rig.compare.get(), &CompareData::stateChanged,
                       &rig.context, [&](MemberId) {
                         if (++told > 3) {
                           return;  // the fetches of the next turn
                         }
                         all_wait();
                         // A listener's own change finds no old data to show
                         // again.
                         rig.display.chooseUnits(1);
                         CHECK(rig.compare->displays_running() == 0);
                       });
  rig.time.advance(CompareData::range_settle - 1ms);
  CHECK(told == 0);
  rig.time.advance(1ms);
  CHECK(told >= 3);
  QObject::disconnect(on_range);
  QObject::disconnect(on_state);
  REQUIRE(rig.land());
  for (const MemberId id : {a, b}) {
    CHECK(rig.fetched(id).requested == settled_range().range);
    CHECK(rig.ready(id).inputs.choice == rig.inputs().choice);
  }
}

TEST_CASE("no display of the range before lands on the new one",
          "[app][compare_data]") {
  // Two displays are being made, and one waits for its turn.
  GlobalPool pool{4};
  Rig rig{any_buoy};
  const std::vector<MemberId> all{
      rig.landed(pensacola()), rig.landed(panama_city()), rig.landed(river())};
  pool.hold(4);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 4; }, 10s));
  rig.display.chooseUnits(1);
  REQUIRE(rig.compare->displays_running() == 2);
  rig.compare->set_range(settled_range());
  rig.time.advance(CompareData::range_settle);
  bool old_data = false;
  QObject::connect(
      rig.compare.get(), &CompareData::stateChanged, &rig.context,
      [&](MemberId id) {
        const auto* const ready = std::get_if<Ready>(&rig.state(id));
        old_data =
            old_data or (ready != nullptr and
                         requested_of(ready->arrival) != settled_range().range);
      });
  for (const MemberId id : all) {
    CHECK(rig.on_its_way(id));
  }
  CHECK(rig.compare->displays_running() == 2);
  pool.release();
  REQUIRE(rig.land());
  CHECK_FALSE(old_data);
  for (const MemberId id : all) {
    CHECK(rig.fetched(id).requested == settled_range().range);
    CHECK(rig.ready(id).inputs.choice == rig.inputs().choice);
  }
}

// ---- The seed ----

TEST_CASE("the selected station's member takes Details' series",
          "[app][compare_data]") {
  Rig rig{answer};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  const Ready shown = std::get<Ready>(rig.details.state());
  const auto arrived = std::get<FetchedArrival>(shown.arrival);
  const std::size_t before = rig.sent();
  rig.time.advance(CompareData::seed_age - 1ms);

  SECTION("as they are shown, with Details' range") {
    const MemberId id = rig.add(pensacola());
    CHECK(rig.on_its_way(id));
    rig.turn();
    CHECK(rig.ready(id).shown == shown.shown);
    CHECK(rig.fetched(id).fetched == arrived.fetched);
    CHECK(instants_of(rig.range()) == arrived.requested);
    CHECK(rig.sent() == before);
    CHECK_FALSE(rig.told_inside_set);

    // The others are asked for the same instants.
    const MemberId other = rig.landed(panama_city());
    CHECK(rig.fetched(other).requested == arrived.requested);
    CHECK(rig.sent() == before + 1);
  }
  SECTION("when it is not the first to join, in the same turn") {
    rig.add(panama_city());
    const MemberId id = rig.add(pensacola());
    rig.turn();
    CHECK(rig.ready(id).shown == shown.shown);
    CHECK(instants_of(rig.range()) == arrived.requested);
  }
  SECTION("over another range it is fetched") {
    rig.landed(panama_city());
    REQUIRE(instants_of(rig.range()) != arrived.requested);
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
    CHECK(source_of(rig.ready(id).arrival) == source_of(shown.arrival));
    CHECK(rig.sent() == before);
  }
  SECTION("a Query already at another range gives that one") {
    const MemberId id = rig.add(pensacola());
    rig.query.setCustomRange(
        settled_range().range.begin().time_since_epoch().count(),
        settled_range().range.end().time_since_epoch().count());
    // The fetch's turn before Details'.
    rig.turn();
    CHECK(instants_of(rig.range()) == settled_range().range);
    REQUIRE(rig.land());
    CHECK(rig.fetched(id).requested == settled_range().range);
  }
}

TEST_CASE("a seed has the gauge's own series, and none of the runs beside it",
          "[app][compare_data][runs]") {
  Rig rig{answer};
  mov::test::app::without_other_networks(rig.layers);
  static_cast<void>(mov::test::app::add_run(rig.projects,
                                            mov::test::app::run_of_five_days(),
                                            QStringLiteral("Fine mesh")));
  rig.selection.select(pensacola());
  mov::test::app::choose_range(rig, {.range = mov::test::app::five_days()});
  rig.turn();
  REQUIRE(mov::test::drive_until(
      [&rig] {
        rig.turn();
        return rig.details.chart()->content().series().size() == 4;
      },
      30s));
  const std::size_t sent = rig.sent();
  const MemberId id = rig.landed(pensacola());
  CHECK(rig.sent() == sent);
  const Ready taken = rig.ready(id);
  CHECK(taken.shown == std::get<Ready>(rig.details.state()).shown);
  CHECK(taken.shown->series().series.size() == 3);
  CHECK(std::ranges::all_of(
      taken.shown->chart().series(),
      [](const mov::app::ChartSeries& s) { return s.owner == pensacola(); }));
}

TEST_CASE("Details' series are no seed once they are out of date",
          "[app][compare_data]") {
  Rig rig{answer};
  const core::Between reaches = between(test_now() - 24h, test_now() + 12h);
  const bool latest = GENERATE(true, false);
  CAPTURE(latest);
  if (not latest) {
    rig.query.setCustomRange(reaches.range.begin().time_since_epoch().count(),
                             reaches.range.end().time_since_epoch().count());
  }
  rig.select(pensacola());
  REQUIRE(rig.settle());
  const Ready shown = std::get<Ready>(rig.details.state());
  const std::size_t before = rig.sent();
  SECTION("ten minutes old") {
    rig.time.advance(CompareData::seed_age);
    const MemberId id = rig.landed(pensacola());
    CHECK(rig.sent() > before);
    CHECK(rig.fetched(id).fetched == rig.time.now());
    CHECK(instants_of(rig.range()) ==
          core::range_at(rig.query.request().range, rig.time.now()));
  }
  SECTION("those the member has, when a refresh asks for newer ones") {
    const MemberId id = rig.landed(pensacola());
    REQUIRE(rig.sent() == before);
    rig.time.advance(CompareData::seed_age / 2);
    rig.compare->refresh();
    rig.turn();
    REQUIRE(rig.land());
    CHECK(rig.sent() > before);
    CHECK(rig.fetched(id).fetched == rig.time.now());
  }
}

TEST_CASE("a refresh and a Retry take nothing from Details",
          "[app][compare_data][refresh]") {
  Rig rig{answer};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  const auto of_details = [&rig] {
    return source_of(std::get<Ready>(rig.details.state()).arrival);
  };
  const bool by_refresh = GENERATE(true, false);
  CAPTURE(by_refresh);
  if (by_refresh) {
    rig.landed(pensacola());
    rig.time.advance(1min);
    rig.details.refresh();  // newer than the member's, and of the same days
    REQUIRE(rig.settle());
    rig.compare->refresh();
  } else {
    const MemberId id = rig.add(pensacola());
    rig.compare->cancel(id);
    rig.compare->retry(id);
  }
  const std::size_t sent = rig.sent();
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.sent() > sent);
  const MemberId id = must(rig.set.members()[0]).id;
  CHECK(source_of(rig.ready(id).arrival) != of_details());
}

TEST_CASE("a seeded member is fetched for another range",
          "[app][compare_data]") {
  Rig rig{answer};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  const MemberId id = rig.landed(pensacola());
  const std::size_t before = rig.sent();
  rig.compare->set_range(settled_range());
  rig.time.advance(CompareData::range_settle);
  REQUIRE(rig.land());
  CHECK(rig.sent() == before + 2);
  CHECK(rig.fetched(id).requested == settled_range().range);
  CHECK(rig.fetched(id).request.range == core::QueryRange{settled_range()});
  // A changed choice then asks again over that range.
  install_pensacola(rig, R"({"observed": ["six_minute"],
      "datums_offered": ["MLLW"], "datums": {"MLLW": -0.188}})");
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.fetched(id).requested == settled_range().range);
}

// ---- A changed choice ----

TEST_CASE("a new catalog fetches again only for another request",
          "[app][compare_data]") {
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
    CHECK(rig.shows<Drawn>(id));
    rig.turn();
    CHECK(rig.on_its_way(id));
    REQUIRE(rig.land());
    CHECK(rig.sent() == before + 1);
    CHECK(rig.ready(id).shown->series().series.size() == 1);
  }
  CHECK_FALSE(rig.told_inside_set);
}

TEST_CASE("a changed choice aborts the request before it",
          "[app][compare_data]") {
  Rig rig{hang};
  const MemberId id = rig.add(pensacola());
  rig.turn();
  REQUIRE(mov::test::drive_until([&] { return rig.sent() == 1; }, 10s));
  const HttpRequest old = rig.fake.log->requests.front();
  install_pensacola(rig, R"({"observed": ["six_minute"],
      "datums_offered": ["MLLW"], "datums": {"MLLW": -0.188}})");
  rig.turn();
  REQUIRE(mov::test::drive_until(
      [&] {
        return rig.sent() == 2 and
               rig.fake.log->count(FakeLog::Kind::aborted) == 1;
      },
      10s));
  CHECK_FALSE(rig.fake.transport->complete(old.url.toString(), answer(old)));
  const HttpRequest latest = rig.fake.log->requests.back();
  CHECK(latest.url.toString().contains(QStringLiteral("MLLW")));
  REQUIRE(rig.fake.transport->complete(QString{}, answer(latest)));
  REQUIRE(rig.land());
  CHECK(rig.ready(id).shown->series().series.size() == 1);
}

TEST_CASE("data are labelled with the request that brought them",
          "[app][compare_data]") {
  // The choice changes, and the old answer comes before the turn that acts on
  // it: a range is settling.
  Rig rig{hang};
  const MemberId id = rig.add(pensacola());
  rig.turn();
  REQUIRE(mov::test::drive_until([&] { return rig.sent() == 1; }, 10s));
  const view::StationChoice asked =
      view::station_choice(rig.set.find(id)->choice);
  rig.compare->set_range(settled_range());
  install_pensacola(rig, R"({"observed": ["six_minute"],
      "datums_offered": ["MLLW"], "datums": {"MLLW": -0.188}})");
  REQUIRE(view::station_choice(rig.set.find(id)->choice) != asked);
  REQUIRE(mov::test::drive_until(
      [&] {
        if (rig.fake.transport->hanging() > 0) {
          std::ignore = rig.fake.transport->complete(
              QString{}, answer(rig.fake.log->requests.back()));
        }
        return not rig.on_its_way(id);
      },
      30s));
  CHECK(rig.fetched(id).request.station == asked);
  CHECK(rig.ready(id).shown->series().series.size() == 3);
}

// ---- Cancel, Retry and a member that stops ----

TEST_CASE("cancel ends a member's fetch, and nothing else",
          "[app][compare_data]") {
  Rig rig{hang};
  const MemberId a = rig.add(pensacola());
  const MemberId b = rig.add(river());
  SECTION("before it starts") {
    rig.compare->cancel(a);
    CHECK(rig.shows<Cancelled>(a));
    rig.turn();
    CHECK(rig.shows<Cancelled>(a));
    REQUIRE(mov::test::drive_until([&] { return rig.sent() == 1; }, 10s));
    CHECK_FALSE(is_coops(rig.fake.log->requests.front()));
  }
  SECTION("while it loads") {
    rig.turn();
    REQUIRE(mov::test::drive_until([&] { return rig.sent() >= 2; }, 10s));
    rig.compare->cancel(a);
    CHECK(rig.shows<Cancelled>(a));
  }
  CHECK(rig.on_its_way(b));
  // Again from the start.
  rig.compare->retry(a);
  CHECK(rig.on_its_way(a));
  rig.turn();
  REQUIRE(mov::test::drive_until([&] { return rig.fake.log->live == 2; }, 10s));
  rig.set.remove(a);
  rig.set.remove(b);
  CHECK(rig.idle());
}

TEST_CASE("cancel ends a member wherever it is on its way",
          "[app][compare_data]") {
  // From inside each state's own signal, or before the first turn.
  const std::size_t at =
      GENERATE(MemberState{Waiting{}}.index(), MemberState{Fetching{}}.index(),
               MemberState{Displaying{}}.index());
  CAPTURE(at);
  Rig rig{answer};
  const MemberId id = rig.add(pensacola());
  std::vector<std::size_t> after;
  const auto cancel_there = [&](MemberId told) {
    if (rig.state(told).index() == at and after.empty()) {
      REQUIRE(can_cancel(rig.state(told)));
      after.push_back(at);
      rig.compare->cancel(told);
      CHECK(rig.shows<Cancelled>(told));
    } else if (not after.empty()) {
      after.push_back(rig.state(told).index());
    }
  };
  QObject::connect(rig.compare.get(), &CompareData::stateChanged, &rig.context,
                   cancel_there);
  cancel_there(id);
  rig.turn();
  REQUIRE(rig.land());
  REQUIRE(mov::test::drive_until(
      [&] { return rig.compare->displays_running() == 0; }, 10s));
  CHECK(rig.shows<Cancelled>(id));
  // Told of once, and of nothing after.
  CHECK(std::ranges::count(after, MemberState{Cancelled{}}.index()) == 1);
  CHECK(after.size() == 2);
  // Again: there is nothing to cancel.
  rig.compare->cancel(id);
  CHECK(after.size() == 2);

  // It stays so whatever else changes, until the user asks.
  const std::size_t sent = rig.sent();
  rig.compare->set_range(settled_range());
  rig.time.advance(CompareData::range_settle);
  install_pensacola(rig, R"({"observed": ["six_minute"],
      "datums_offered": ["MLLW"], "datums": {"MLLW": -0.188}})");
  rig.display.chooseUnits(1);
  rig.turn();
  CHECK(rig.shows<Cancelled>(id));
  CHECK(rig.sent() == sent);
  SECTION("for this member") { rig.compare->retry(id); }
  SECTION("for all") { rig.compare->refresh(); }
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.fetched(id).requested == settled_range().range);
}

TEST_CASE("a Retry is told of once, and refused where there are data",
          "[app][compare_data]") {
  bool broken = true;
  Rig rig{[&broken](const HttpRequest& r) {
    return broken ? json("nothing here", 404) : answer(r);
  }};
  const MemberId id = rig.landed(pensacola());
  REQUIRE(rig.shows<Failed>(id));
  broken = false;
  const int before = rig.changes[id];
  rig.compare->retry(id);
  rig.compare->retry(id);
  CHECK(rig.shows<Waiting>(id));
  CHECK(rig.changes[id] == before + 1);
  rig.turn();
  REQUIRE(rig.land());
  const int landed = rig.changes[id];
  const std::size_t sent = rig.sent();
  rig.compare->retry(id);
  rig.turn();
  CHECK(rig.shows<Drawn>(id));
  CHECK(rig.changes[id] == landed);
  CHECK(rig.sent() == sent);
}

TEST_CASE("a member whose host is silent stalls, and can be retried",
          "[app][compare_data]") {
  bool silent = true;
  Rig rig{
      [&silent](const HttpRequest& r) { return silent ? hang(r) : answer(r); }};
  const MemberId id = rig.add(pensacola());
  rig.turn();
  REQUIRE(mov::test::drive_until([&] { return rig.sent() == 1; }, 10s));
  rig.time.advance(mov::app::StationFetch::stall_timeout);
  CHECK(rig.shows<Stalled>(id));
  CHECK(can_retry(rig.state(id)));
  silent = false;
  rig.compare->retry(id);
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.shows<Drawn>(id));
}

TEST_CASE("cancel leaves data that came, and one that left",
          "[app][compare_data]") {
  Rig rig{answer};
  const MemberId id = rig.landed(pensacola());
  rig.compare->cancel(id);
  CHECK(rig.shows<Drawn>(id));
  rig.set.remove(id);
  rig.compare->cancel(id);
  rig.compare->retry(id);
  rig.compare->refresh();
  rig.time.advance(1s);
  CHECK(rig.compare->state(id) == nullptr);
}

// ---- Displays ----

TEST_CASE("units and zone show the series held again, and fetch nothing",
          "[app][compare_data]") {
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
  CHECK(english.shown->text().unit_line == QStringLiteral("ft above MSL"));
  CHECK(source_of(english.arrival) == source_of(metric.arrival));
  // A zone alone words the same series.
  rig.set_zone("UTC");
  REQUIRE(mov::test::drive_until(all_current, 30s));
  CHECK(rig.ready(gauge).shown->shared() == english.shown->shared());
  CHECK(rig.sent() == before);
}

TEST_CASE("at most two displays are made at once", "[app][compare_data]") {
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
  CHECK(rig.compare->displays_running() == CompareData::max_displays);
  // Superseded ones count until they are done, however often it changes.
  rig.display.chooseUnits(0);
  CHECK(rig.compare->displays_running() == CompareData::max_displays);
  rig.display.chooseUnits(1);
  CHECK(rig.compare->displays_running() == CompareData::max_displays);
  std::size_t most = 0;
  QObject::connect(
      rig.compare.get(), &CompareData::stateChanged, &rig.context,
      [&] { most = std::max(most, rig.compare->displays_running()); });
  pool.release();
  REQUIRE(mov::test::drive_until(
      [&] {
        return std::ranges::all_of(all, [&](MemberId id) {
          return rig.ready(id).inputs.choice == rig.inputs().choice;
        });
      },
      30s));
  CHECK(most <= CompareData::max_displays);
  REQUIRE(mov::test::drive_until(
      [&] { return rig.compare->displays_running() == 0; }, 30s));
}

TEST_CASE("units put back drop the display under way", "[app][compare_data]") {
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
          "[app][compare_data]") {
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

// ---- Project stations ----

TEST_CASE("a project station's data come from memory", "[app][compare_data]") {
  Rig rig{answer};
  const view::ProjectStationRef station = project_station(rig);
  std::vector<std::size_t> seen;
  QObject::connect(rig.compare.get(), &CompareData::stateChanged, &rig.context,
                   [&](MemberId id) { seen.push_back(rig.state(id).index()); });
  const MemberId id = rig.landed(station);
  CHECK(seen ==
        std::vector{MemberState{Displaying{}}.index(), rig.state(id).index()});
  CHECK(rig.shows<Drawn>(id));
  const Ready ready = rig.ready(id);
  CHECK(station_of(ready.arrival) == view::StationRef{station});
  const mov::app::ProjectLayer* const layer = rig.projects.find(station.layer);
  REQUIRE(layer != nullptr);
  CHECK(source_of(ready.arrival) ==
        mov::app::SeriesSource{
            mov::test::app::series_as_read(stations_of(*layer)->data(), 0)});
  // All of its file, whatever the set's range is.
  CHECK_FALSE(requested_of(ready.arrival).has_value());
  CHECK_FALSE(can_retry(rig.state(id)));
  CHECK(rig.sent() == 0);
  CHECK(Network::live_jobs() == 0);
  CHECK_FALSE(rig.told_inside_set);
}

TEST_CASE("a project station is Details' display when Details shows it",
          "[app][compare_data]") {
  Rig rig{answer};
  const view::ProjectStationRef station = project_station(rig);
  rig.select(station);
  REQUIRE(rig.settle());
  const Ready shown = std::get<Ready>(rig.details.state());
  // It never goes out of date.
  rig.time.advance(CompareData::seed_age * 2);
  SECTION("as it is shown") {
    const MemberId id = rig.add(station);
    rig.turn();
    CHECK(rig.ready(id).shown == shown.shown);
  }
  SECTION("in the units of now") {
    GlobalPool pool{1};
    pool.hold(1);
    REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 10s));
    const MemberId id = rig.add(station);
    rig.display.chooseUnits(1);
    rig.turn();
    CHECK(rig.shows<Displaying>(id));
    pool.release();
    REQUIRE(rig.land());
    CHECK(rig.ready(id).inputs == rig.inputs());
  }
  SECTION("not when Details shows another station of the same layer") {
    const MemberId id = rig.landed(
        view::ProjectStationRef{.layer = station.layer, .station = 1});
    CHECK(rig.ready(id).shown != shown.shown);
    CHECK(source_of(rig.ready(id).arrival) != source_of(shown.arrival));
  }
  SECTION("not when Details shows the same station of another layer") {
    const MemberId id = rig.landed(project_station(rig));
    CHECK(rig.ready(id).shown != shown.shown);
  }
}

TEST_CASE("a new range and a refresh leave a project station alone",
          "[app][compare_data]") {
  GlobalPool pool{1};
  Rig rig{answer};
  const MemberId gauge = rig.landed(pensacola());
  SECTION("with its data shown") {
    const MemberId id = rig.landed(project_station(rig));
    const auto shown = rig.ready(id).shown;
    const int changes = rig.changes[id];
    rig.compare->set_range(settled_range());
    // Shown while the range is told of, when the gauge no longer is.
    int told = 0;
    const auto on_range = QObject::connect(
        rig.compare.get(), &CompareData::rangeChanged, &rig.context, [&] {
          ++told;
          CHECK(rig.shows<Waiting>(gauge));
          CHECK(rig.ready(id).shown == shown);
        });
    rig.time.advance(CompareData::range_settle);
    CHECK(told == 1);
    QObject::disconnect(on_range);
    CHECK(rig.on_its_way(gauge));
    CHECK(rig.ready(id).shown == shown);
    REQUIRE(rig.land());
    rig.compare->set_range(view::default_range);
    rig.time.advance(1h);
    rig.compare->refresh();
    rig.turn();
    REQUIRE(rig.land());
    CHECK(rig.ready(id).shown == shown);
    CHECK(rig.changes[id] == changes);
  }
  SECTION("with its display being made") {
    pool.hold(1);
    REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 10s));
    const MemberId id = rig.add(project_station(rig));
    rig.turn();
    REQUIRE(rig.shows<Displaying>(id));
    rig.compare->set_range(settled_range());
    rig.time.advance(CompareData::range_settle);
    CHECK(rig.shows<Displaying>(id));
    CHECK(rig.compare->displays_running() == 1);
    pool.release();
    REQUIRE(rig.land());
    // Its data are here, and end before the gauge's range.
    CHECK(rig.shows<Elsewhere>(id));
    CHECK(rig.changes[id] == 2);
  }
  SECTION("a cancelled one comes back by the refresh alone") {
    const MemberId id = rig.add(project_station(rig));
    rig.compare->cancel(id);
    rig.compare->set_range(settled_range());
    rig.time.advance(CompareData::range_settle);
    REQUIRE(rig.land());
    CHECK(rig.shows<Drawn>(gauge));
    CHECK(rig.shows<Cancelled>(id));
    rig.compare->refresh();
    rig.turn();
    REQUIRE(rig.land());
    CHECK(std::holds_alternative<Ready>(rig.state(id)));
  }
  SECTION("but one that joins while a range settles waits with the others") {
    rig.compare->set_range(settled_range());
    const MemberId id = rig.add(project_station(rig));
    rig.turn();
    CHECK(rig.shows<Waiting>(id));
    rig.time.advance(CompareData::range_settle);
    REQUIRE(rig.land());
    // Its data are here, and end before the gauge's range.
    CHECK(rig.shows<Elsewhere>(id));
  }
}

TEST_CASE("a project station is shown under a range that fits no time",
          "[app][compare_data]") {
  Rig rig{answer};
  const MemberId gauge = rig.landed(pensacola());
  const MemberId before = rig.landed(project_station(rig));
  const auto shown = rig.ready(before).shown;
  rig.compare->set_range(endless_range());
  rig.time.advance(CompareData::range_settle);
  const MemberId after = rig.landed(project_station(rig));
  CHECK(rig.shows<NotOffered>(gauge));
  CHECK(rig.ready(before).shown == shown);
  CHECK(std::holds_alternative<Ready>(rig.state(after)));
}

TEST_CASE("units, Cancel and Retry of a project station ask nothing",
          "[app][compare_data]") {
  Rig rig{answer};
  const MemberId id =
      rig.add(project_station(rig, "io/imeds/header_unit_ft.imeds"));
  rig.compare->cancel(id);
  rig.turn();
  CHECK(rig.shows<Cancelled>(id));
  rig.compare->retry(id);
  rig.turn();
  REQUIRE(rig.land());
  const Ready metric = rig.ready(id);
  rig.display.chooseUnits(1);
  REQUIRE(mov::test::drive_until(
      [&] { return rig.ready(id).inputs == rig.inputs(); }, 30s));
  CHECK(metric.shown->text().unit_line.startsWith(QStringLiteral("m")));
  CHECK(rig.ready(id).shown->text().unit_line.startsWith(QStringLiteral("ft")));
  CHECK(source_of(rig.ready(id).arrival) == source_of(metric.arrival));
  CHECK(rig.sent() == 0);
}

TEST_CASE("a changed shift reaches its layer's members, and no other",
          "[app][compare_data]") {
  GlobalPool pool{1};
  Rig rig{answer};
  const auto add_run = [&](QString name) {
    return mov::test::app::add_table(rig.projects, mov::test::app::run_table(),
                                     std::move(name));
  };
  const view::LayerId layer = add_run(QStringLiteral("run"));
  const MemberId moved =
      rig.landed(view::ProjectStationRef{.layer = layer, .station = 0});
  const MemberId other = rig.landed(view::ProjectStationRef{
      .layer = add_run(QStringLiteral("other")), .station = 0});
  const auto first_value = [&](MemberId id) {
    return rig.ready(id).shown->series().series.front().plot().values().front();
  };
  const auto beside = rig.ready(other).shown;
  const Ready before = rig.ready(moved);
  const double value = first_value(moved);
  SECTION("its series are derived anew") {
    mov::test::app::shift(rig.projects, layer, 0.5);
    REQUIRE(mov::test::drive_until(
        [&] { return rig.ready(moved).shown != before.shown; }, 30s));
    CHECK(first_value(moved) == Catch::Approx(value + 0.5));
  }
  SECTION("put back while it is on its way, nothing is another") {
    pool.hold(1);
    REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 10s));
    mov::test::app::shift(rig.projects, layer, 0.5);
    mov::test::app::shift(rig.projects, layer, 0.0);
    pool.release();
    REQUIRE(mov::test::drive_until(
        [&] { return rig.compare->displays_running() == 0; }, 30s));
    CHECK(rig.ready(moved).shown == before.shown);
  }
  CHECK(rig.ready(other).shown == beside);
}

TEST_CASE("a removed layer leaves nothing, and touches nothing else",
          "[app][compare_data]") {
  GlobalPool pool{1};
  Rig rig{answer};
  // As AppState has it.
  QObject::connect(&rig.projects, &mov::app::ProjectLayerListModel::removed,
                   &rig.set, &CompareSet::forget_layer);
  const view::ProjectStationRef station = project_station(rig);
  const view::ProjectStationRef second{.layer = station.layer, .station = 1};
  const std::weak_ptr data = stations_of(rig.projects.layers().front())->data();
  const MemberId gauge = rig.landed(pensacola());
  const auto beside = rig.ready(gauge).shown;
  const int changes = rig.changes[gauge];
  const CompareRange range = rig.range();

  // Before their turn, with their displays being made, or shown.
  const std::string at = GENERATE("waiting", "displaying", "shown");
  CAPTURE(at);
  const bool shown = at == "shown";
  if (not shown) {
    pool.hold(1);
    REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 10s));
  }
  const std::vector members{rig.add(station), rig.add(second)};
  if (at != "waiting") {
    rig.turn();
  }
  if (shown) {
    REQUIRE(rig.land());
    pool.hold(1);
  }
  for (const MemberId id : members) {
    CHECK(rig.shows<Waiting>(id) == (at == "waiting"));
    CHECK(rig.shows<Displaying>(id) == (at == "displaying"));
  }
  rig.projects.remove(0);
  for (const MemberId id : members) {
    CHECK(rig.compare->state(id) == nullptr);
  }
  CHECK(rig.ready(gauge).shown == beside);
  CHECK(rig.changes[gauge] == changes);
  CHECK(rig.range() == range);
  pool.release();
  CHECK(mov::test::drive_until(
      [&] { return data.expired() and rig.compare->displays_running() == 0; },
      30s));
}

// ---- Leaving ----

TEST_CASE("a member that leaves cancels its requests", "[app][compare_data]") {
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
  CHECK(rig.on_its_way(all[0]));
  CHECK(rig.compare->state(all[1]) == nullptr);
  rig.set.remove(all[0]);
  rig.set.remove(all[2]);
  CHECK(rig.idle());
  CHECK(rig.time.active_timers() == 0);
}

TEST_CASE("a station taken out and put back gets nothing of its last stay",
          "[app][compare_data]") {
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
  CHECK(rig.on_its_way(second));
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.shows<Drawn>(second));
  CHECK(rig.changes[first] == changes);
}

TEST_CASE("a member can be taken out as it is told of", "[app][compare_data]") {
  // As its fetch starts, its data come, its display lands, or it fails.
  constexpr std::size_t ready = 3;
  static_assert(
      std::is_same_v<std::variant_alternative_t<ready, MemberState>, Ready>);
  const std::size_t failed = MemberState{Failed{}}.index();
  const std::size_t at =
      GENERATE_COPY(MemberState{Fetching{}}.index(),
                    MemberState{Displaying{}}.index(), ready, failed);
  CAPTURE(at);
  Rig rig{[refuses = at == failed](const HttpRequest& r) {
    return refuses ? json("nothing here", 404) : answer(r);
  }};
  bool taken = false;
  QObject::connect(rig.compare.get(), &CompareData::stateChanged, &rig.context,
                   [&](MemberId id) {
                     if (rig.state(id).index() == at) {
                       rig.set.remove(id);
                       taken = true;
                     }
                   });
  rig.add(pensacola());
  rig.turn();
  REQUIRE(mov::test::drive_until([&] { return taken; }, 30s));
  CHECK(rig.idle());
  CHECK(rig.compare->range() == nullptr);
}

TEST_CASE("everyone can be taken out as the range is told of",
          "[app][compare_data]") {
  Rig rig{answer};
  rig.add(pensacola());
  rig.add(buoy(1));
  QObject::connect(
      rig.compare.get(), &CompareData::rangeChanged, &rig.context, [&] {
        for (const auto& member : CompareSet::Members{rig.set.members()}) {
          if (member) {
            rig.set.remove(member->id);
          }
        }
      });
  rig.turn();
  CHECK(rig.compare->range() == nullptr);
  CHECK(rig.sent() == 0);
  CHECK(rig.idle());
}

// ---- The request gate ----

TEST_CASE("six members stay within the request gate", "[app][compare_data]") {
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
  rig.time.advance(CompareData::range_settle);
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

TEST_CASE("the selected station goes before the compared ones",
          "[app][compare_data]") {
  Rig rig{hang};
  for (const int n : {1, 2, 3}) {
    rig.add(buoy(n));
  }
  rig.turn();
  REQUIRE(mov::test::drive_until([&] { return rig.sent() == 1; }, 10s));
  rig.select(buoy(9));
  REQUIRE(rig.fake.transport->complete(
      QString{}, any_buoy(rig.fake.log->requests.front())));
  REQUIRE(mov::test::drive_until([&] { return rig.sent() == 2; }, 10s));
  CHECK(rig.fake.log->requests.back().url.toString().contains(
      QStringLiteral("42009")));
}

TEST_CASE("the selected station behind silent compared ones is told in time",
          "[app][compare_data][stall]") {
  Rig rig{hang, *fetch::RetryPolicy::make(
                    {.max_attempts = 8, .base = 1ms, .cap = 1ms})};
  std::vector<MemberId> compared;
  for (const int n : {1, 2, 3, 4, 5}) {
    compared.push_back(rig.add(buoy(n)));
  }
  rig.turn();
  rig.select(buoy(6));
  const core::Time begin = rig.time.now();
  const auto loading = [&] {
    return rig.details.kind() == mov::app::Details::Kind::Loading;
  };
  REQUIRE(mov::test::drive_until(
      [&] { return rig.details.progressText() != QStringLiteral("Starting"); },
      10s));
  QString said;  // behind the first of them, before its own turn
  while (loading()) {
    REQUIRE(mov::test::drive_until(
        [&] { return rig.fake.transport->hanging() > 0; }, 10s));
    // The Network gives up on a silent exchange after 30 s.
    rig.time.advance(30s);
    if (said.isEmpty()) {
      said = rig.details.progressText();
    }
    std::ignore = rig.fake.transport->complete(
        QString{},
        FakeResponse{.what = fetch::TransportErrc::inactivity_timeout});
  }
  CHECK(said == QStringLiteral("Waiting for other requests"));
  CHECK(rig.details.kind() == mov::app::Details::Kind::Stalled);
  CHECK(rig.time.now() - begin == mov::app::StationFetch::stall_timeout);
  for (const MemberId id : compared) {
    CHECK(rig.shows<Stalled>(id));
  }
}

// ---- Stress ----

namespace {

/// Whether `rig`'s comparison ever shows a saved answer over newer data of the
/// same question and instants: once such data have been shown, no saved answer
/// to it is taken afterwards. A member takes its data when it leaves Waiting or
/// Fetching. Its observe() goes into a slot of CompareData::stateChanged; it
/// hears Details by itself.
///
/// Newer than a session's answers are the data that come while it is open. It
/// is opened to be seen as it was saved, whatever was fetched before; and those
/// data may be shown again after, in other units for one.
class OldOverNewer {
 public:
  explicit OldOverNewer(Rig& rig) : rig_{&rig} {
    QObject::connect(&rig.saved, &mov::app::SavedAnswers::replaced,
                     &rig.context, [this] {
                       newer_.clear();
                       ++session_;
                     });
    QObject::connect(&rig.fetch, &mov::app::SelectionFetch::outcome,
                     &rig.context,
                     [this](mov::app::FetchGeneration, const auto& outcome) {
                       if (std::holds_alternative<mov::app::Fetched>(outcome)) {
                         details_session_ = session_;
                       }
                     });
    QObject::connect(
        &rig.details, &mov::app::Details::stateChanged, &rig.context, [this] {
          const auto* const ready = std::get_if<Ready>(&rig_->details.state());
          const auto asked = view::question_of(rig_->query.request());
          if (ready != nullptr and asked) {
            note(ready->arrival, asked->choice, details_session_);
          }
        });
  }

  /// The state of `member` changed to `state`. False: the answer it shows is
  /// older than data that were shown before it was taken.
  [[nodiscard]] bool observe(const Member& member, const MemberState& state) {
    if (const auto* const newer = rig_->compare->refreshing(member.id)) {
      // What is shown was judged when it came.
      if (std::holds_alternative<Displaying>(*newer)) {
        coming_.try_emplace(member.id, now());
      } else {
        coming_.erase(member.id);
      }
      return true;
    }
    const auto coming = coming_.extract(member.id);
    if (std::holds_alternative<Waiting>(state) or
        std::holds_alternative<Fetching>(state)) {
      taken_.erase(member.id);
      return true;
    }
    Taken& taken = taken_.try_emplace(member.id, now()).first->second;
    const auto* const ready = std::get_if<Ready>(&state);
    if (ready == nullptr) {
      return true;
    }
    const auto* const f =
        std::get_if<mov::app::FetchedArrival>(&ready->arrival);
    const SharedAnswer saved = f != nullptr ? mov::app::saved_in(*f) : nullptr;
    const Source source{
        .saved = saved.get(),
        .fetched = f != nullptr ? std::optional{f->fetched} : std::nullopt};
    if (taken.source and *taken.source != source) {
      taken = coming.empty() ? now() : coming.mapped();
    }
    taken.source = source;
    const bool holds =
        saved == nullptr or
        not std::ranges::contains(
            taken.newer, std::pair{saved->asked(), saved->parts().range.at()});
    note(ready->arrival, view::saved_choice(member.choice), taken.session);
    return holds;
  }

  /// Whether what member `id` shows was taken in the session that is open.
  [[nodiscard]] bool of_this_session(MemberId id) const {
    const auto taken = taken_.find(id);
    return taken != taken_.end() and taken->second.session == session_;
  }

 private:
  using Newer = std::vector<std::pair<view::Question, core::TimeRange>>;
  /// Tells the data of a member from those that take their place.
  struct Source {
    const void* saved;
    std::optional<core::Time> fetched;
    friend bool operator==(const Source&, const Source&) = default;
  };
  struct Taken {
    Newer newer;
    int session;
    std::optional<Source> source = std::nullopt;
  };

  [[nodiscard]] Taken now() const {
    return {.newer = newer_, .session = session_};
  }

  /// `came_in`: the session that was open when `arrival` came.
  void note(const mov::app::Arrival& arrival, const view::SavedChoice& choice,
            int came_in) {
    const auto* const f = std::get_if<mov::app::FetchedArrival>(&arrival);
    if (f != nullptr and mov::app::saved_in(*f) == nullptr and
        came_in == session_) {
      newer_.emplace_back(view::Question{.range = f->asked, .choice = choice},
                          f->requested);
    }
  }

  Rig* rig_;
  Newer newer_;
  int session_ = 0;
  int details_session_ = 0;
  /// Of what a member shows, and of the newer data that wait for a display.
  std::map<MemberId, Taken> taken_;
  std::map<MemberId, Taken> coming_;
};

[[nodiscard]] unsigned stress_seed() {
  if (const auto text = mov::test::env("MOV_STRESS_SEED")) {
    return static_cast<unsigned>(std::stoul(*text));
  }
  return std::random_device{}();
}

}  // namespace

TEST_CASE("a session opened over newer data is shown as it was saved",
          "[app][compare_data][saved_answers]") {
  const SharedAnswer kept = answered(saved_river(), settled_range());
  Rig rig{answer};
  OldOverNewer old_over_newer{rig};
  bool holds = true;
  QObject::connect(
      rig.compare.get(), &CompareData::stateChanged, &rig.context,
      [&](MemberId id) {
        holds =
            old_over_newer.observe(*rig.set.find(id), rig.state(id)) and holds;
      });
  const auto compare_over = [&rig](const core::QueryRange& range) {
    rig.compare->set_range(range);
    rig.time.advance(CompareData::range_settle);
    REQUIRE(rig.land());
  };
  const auto shows_saved = [&rig](MemberId id) {
    return mov::app::saved_in(rig.fetched(id)) != nullptr;
  };
  const MemberId id = rig.landed(river());
  compare_over(settled_range());
  REQUIRE_FALSE(shows_saved(id));

  // The data fetched before are told of again: in other units, or as their
  // display lands only now.
  rig.saved.replace({kept});
  rig.display.chooseUnits(1);
  REQUIRE(mov::test::drive_until(
      [&] { return rig.ready(id).inputs == rig.inputs(); }, 30s));
  CHECK_FALSE(shows_saved(id));
  compare_over(view::default_range);
  compare_over(settled_range());
  CHECK(shows_saved(id));
  CHECK(holds);

  // What comes while the session is open is newer, whoever asked for it.
  rig.select(river());
  mov::test::app::choose_range(rig, settled_range());
  rig.turn();
  rig.details.retry();
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == mov::app::Details::Kind::Ready);
  rig.display.chooseUnits(0);
  compare_over(view::default_range);
  compare_over(settled_range());
  CHECK_FALSE(shows_saved(id));
  CHECK(holds);
}

TEST_CASE("compared stations come and go at random points",
          "[.][stress][app][compare_data]") {
  // Members added, removed, retried and cancelled, all of them cleared and put
  // back, the range, the units and the zone changed, a station selected in
  // Details, a project layer removed and another added, 0 to 40 ms apart and
  // from the members' own signals, some with the clock moved past the stall
  // timeout. Half of the requests are cache hits (the range goes between a
  // settled one and the last day). For a while now and then every request is
  // refused. At the end every member is asked again and
  // has its station's data in the inputs of the moment, and nothing is left.
  const unsigned seed = stress_seed();
  INFO("MOV_STRESS_SEED=" << seed);
  auto delays = std::make_shared<std::mt19937>(seed + 1);
  bool refusing = false;
  Rig rig{[delays, &refusing](const HttpRequest& r) {
    FakeResponse response = refusing ? json("no", 403) : any_buoy(r);
    response.when = std::chrono::milliseconds{
        std::uniform_int_distribution<int>{0, 2}(*delays)};
    return response;
  }};
  std::mt19937 rng{seed};
  const auto pick = [&rng](int below) {
    return std::uniform_int_distribution<int>{0, below - 1}(rng);
  };
  // As AppState has it.
  QObject::connect(&rig.projects, &mov::app::ProjectLayerListModel::removed,
                   &rig.selection, &mov::app::Selection::forget_layer);
  QObject::connect(&rig.projects, &mov::app::ProjectLayerListModel::removed,
                   &rig.set, &CompareSet::forget_layer);
  std::vector<view::StationRef> stations{
      pensacola(), panama_city(),
      river(),     buoy(1),
      buoy(2),     buoy(3),
      buoy(4),     ref<mov::test::app::Usgs>("USGS-01646501")};
  // Two stations of the one project layer, last.
  const auto add_layer = [&] {
    view::ProjectStationRef station = project_station(rig);
    stations.emplace_back(station);
    station.station = 1;
    stations.emplace_back(station);
  };
  add_layer();
  // A session with answers over both ranges is opened and closed as well.
  const std::vector<SharedAnswer> answers{
      answered(saved_pensacola(core::coops::ObservedVsPredicted{},
                               core::coops::Datum::msl)),
      answered(saved_river()), answered(saved_buoy()),
      answered(saved_river(), settled_range())};
  mov::app::CompareUndo undo{
      rig.set,
      *rig.compare,
      {.catalogs = rig.layers, .projects = rig.projects}};
  const auto some_station = [&]() -> view::StationRef {
    return stations[static_cast<std::size_t>(
        pick(static_cast<int>(stations.size())))];
  };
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
  OldOverNewer old_over_newer{rig};
  // Once data of a "Latest" range came that are of other instants than the
  // session's, the comparison never stands at the session's again.
  std::vector<core::QueryRange> past;
  std::vector<SharedAnswer> session;
  QObject::connect(&rig.saved, &mov::app::SavedAnswers::replaced, &rig.context,
                   [&] { past.clear(); });
  const auto is_of_session = [&session](const core::QueryRange& range,
                                        const core::TimeRange& at) {
    return std::ranges::any_of(session, [&](const SharedAnswer& a) {
      return a->parts().range.range() == range and a->parts().range.at() == at;
    });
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
        rig.set.toggle(some_station());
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
      case 14:
      case 15:
        rig.selection.select(some_station());
        break;
      case 16:
        rig.projects.remove(0);
        stations.erase(stations.end() - 2, stations.end());
        add_layer();
        break;
      case 17:
        undo.clear();
        break;
      case 18:
        undo.undo();
        break;
      case 19:
        session = pick(4) == 0 ? std::vector<SharedAnswer>{} : answers;
        rig.saved.replace(session);
        break;
      case 20:
        refusing = not refusing;
        break;
      default:
        rig.set_zone(pick(2) == 0 ? "UTC" : "America/Chicago");
        break;
    }
  };
  // A project station shows its own series, whatever Details shows, and is
  // never in a state of a fetch.
  const auto check_project = [&](const view::MemberChoice& choice,
                                 const MemberState& state) {
    const auto* const project = std::get_if<view::ProjectStation>(&choice);
    if (project == nullptr) {
      return;
    }
    expect(not std::holds_alternative<Fetching>(state) and
               not std::holds_alternative<mov::app::Unlisted>(state) and
               not std::holds_alternative<NotOffered>(state) and
               not std::holds_alternative<Stalled>(state),
           "a project station in a state of a fetch");
    const mov::app::ProjectLayer* const layer =
        rig.projects.find(project->ref.layer);
    expect(layer != nullptr, "a member of a removed layer");
    const auto* const ready = std::get_if<Ready>(&state);
    if (ready != nullptr and layer != nullptr) {
      expect(source_of(ready->arrival) ==
                 mov::app::SeriesSource{mov::test::app::series_as_read(
                     stations_of(*layer)->data(), project->ref.station)},
             "another project station's series");
    }
  };
  // At every signal, of every member.
  const auto check_all = [&] {
    const CompareRange* const range = rig.compare->range();
    if (const auto* const settled =
            range != nullptr ? std::get_if<mov::app::SettledRange>(range)
                             : nullptr;
        settled != nullptr and settled->at) {
      expect(not std::ranges::contains(past, settled->asked) or
                 not is_of_session(settled->asked, *settled->at),
             "the session's instants after newer ones");
    }
    for (const auto& member : rig.set.members()) {
      const MemberState* const state =
          member ? rig.compare->state(member->id) : nullptr;
      expect(member.has_value() == (state != nullptr), "a member unknown");
      if (state == nullptr) {
        continue;
      }
      expect(range != nullptr or std::holds_alternative<Waiting>(*state) or
                 std::holds_alternative<Cancelled>(*state),
             "a fetch without a range");
      check_project(member->choice, *state);
      if (const auto* const ready = std::get_if<Ready>(state)) {
        expect(station_of(ready->arrival) == view::station_of(member->choice),
               "another station's data");
        expect(range != nullptr, "data without a range");
        expect(rig.compare->refreshing(member->id) != nullptr or
                   rig.compare->not_refreshed(member->id) != nullptr or
                   range == nullptr or
                   requested_of(ready->arrival) ==
                       (view::is_fetched(member->choice) ? instants_of(*range)
                                                         : std::nullopt),
               "data of another range");
      }
    }
  };
  QObject::connect(rig.compare.get(), &CompareData::rangeChanged, &rig.context,
                   check_all);
  int inside = 0;
  QObject::connect(
      rig.compare.get(), &CompareData::stateChanged, &rig.context,
      [&](MemberId id) {
        expect(not gone.contains(id), "told of a member that left");
        expect(rig.compare->displays_running() <= CompareData::max_displays,
               "too many displays at once");
        const MemberState* const state = rig.compare->state(id);
        const Member* const member = rig.set.find(id);
        expect(state != nullptr and member != nullptr, "no such member");
        if (state == nullptr or member == nullptr) {
          return;
        }
        check_all();
        expect(old_over_newer.observe(*member, *state),
               "a saved answer over newer data");
        if (const auto* const ready = std::get_if<Ready>(state)) {
          if (rig.compare->refreshing(id) == nullptr) {
            ++landed;
          }
          const auto* const f =
              std::get_if<mov::app::FetchedArrival>(&ready->arrival);
          const SharedAnswer saved =
              f != nullptr ? mov::app::saved_in(*f) : nullptr;
          if (f != nullptr and saved == nullptr and
              old_over_newer.of_this_session(id) and
              std::holds_alternative<core::Latest>(f->asked) and
              not is_of_session(f->asked, f->requested)) {
            past.push_back(f->asked);
          }
          // What waits for newer data is told of before it has other units.
          expect(rig.compare->refreshing(id) != nullptr or
                     rig.compare->not_refreshed(id) != nullptr or
                     ready->inputs == mov::app::display_inputs(
                                          rig.display.choice(),
                                          view::station_choice(member->choice)),
                 "a display of other inputs");
        }
        // One in six acts from here, but not without end.
        if (inside < 2 and pick(6) == 0) {
          ++inside;
          act(pick(22));
          --inside;
        }
      });

  int actions = 0;
  bool acting = true;
  int stalls = 0;
  QTimer timer;
  timer.setSingleShot(true);
  QObject::connect(&timer, &QTimer::timeout, &rig.context, [&] {
    act(pick(22));
    if (stalls < 5 and pick(60) == 0) {
      ++stalls;
      rig.time.advance(mov::app::StationFetch::stall_timeout);
    } else {
      // Mostly just the turn; now and then the range settles.
      rig.time.advance(pick(4) == 0 ? CompareData::range_settle : 0ms);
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
  refusing = false;
  rig.time.advance(CompareData::range_settle);
  CHECK(rig.land());
  rig.compare->refresh();
  // Of files alone each is asked for itself.
  std::ranges::for_each(CompareSet::Members{rig.set.members()},
                        [&rig](const auto& member) {
                          if (member) {
                            rig.compare->retry(member->id);
                          }
                        });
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
