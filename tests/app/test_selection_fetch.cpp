// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The selected station's fetch (mov/app/selection_fetch.hpp;
// docs/gui-design.md §4.3, §8): a fetch per provider, USGS series then
// data, the outcomes that send nothing, one fetch per turn, the request
// compared at its own `now`, reselection and Cancel stopping the exchange,
// the stall timer, Retry, display edits that fetch nothing, and hidden
// [stress] cases (ctest mov_app_selection_fetch_stress) that reselect,
// cancel and retry at random points, against a job and against cache hits.

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QUrlQuery>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/selection_fetch.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/wire/service.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/usgs_series_menu.hpp"
#include "saved_answer_support.hpp"

namespace {

using mov::app::Cancelled;
using mov::app::Failed;
using mov::app::Fetched;
using mov::app::FetchGeneration;
using mov::app::Idle;
using mov::app::NotOffered;
using mov::app::Restored;
using mov::app::SelectionFetch;
using mov::app::SelectionOutcome;
using mov::app::SharedAnswer;
using mov::app::Stalled;
using mov::app::Unlisted;
using mov::providers::Network;
using mov::providers::NetworkOptions;
using mov::test::must;
using mov::test::app::Coops;
using mov::test::app::coops_stations;
using mov::test::app::layer_of;
using mov::test::app::Ndbc;
using mov::test::app::ref;
using mov::test::app::test_now;
using mov::test::app::Usgs;
using mov::test::providers::answer;
using mov::test::providers::bytes_of;
using mov::test::providers::FakeAnswer;
using mov::test::providers::FakeLog;
using mov::test::providers::FakeResponse;
using mov::test::providers::FakeTransport;
using mov::test::providers::Hang;
using mov::test::providers::hang;
using mov::test::providers::HttpRequest;
using mov::test::providers::is_coops;
using mov::test::providers::json;
using mov::test::providers::usgs_answer;
namespace core = mov::core;
namespace fetch = mov::fetch;
namespace view = mov::view;
using namespace std::chrono_literals;

const auto pensacola = [] { return ref<Coops>("8729840"); };
const auto panama_city = [] { return ref<Coops>("8729108"); };
const auto buoy = [] { return ref<Ndbc>("41002"); };
const auto river = [] { return ref<Usgs>("USGS-01646500"); };

/// Whether `raw` is the series of `selected`: the same provider and
/// station id.
bool is_of(const std::optional<view::StationRef>& selected,
           const mov::app::RawSeries& raw) {
  const auto same = [&selected]<class P>(const core::StationId<P>& id) {
    const auto* ref =
        selected ? std::get_if<view::CatalogRef<P>>(&*selected) : nullptr;
    return ref != nullptr and ref->id == id;
  };
  return std::visit(
      [&](const auto& fetched) { return same(fetched.value.station); }, raw);
}

/// What a SelectionFetch signalled, checked as it lands:
/// - a fetch's progressed and outcome carry its started's generation (a
///   Cancelled may carry a restart's that never started; Idle, Unlisted and
///   NotOffered have no started);
/// - progress never decreases within a step;
/// - a Fetched is the selected station's.
struct Record {
  Record(const SelectionFetch& fetch, const mov::app::Selection& selection) {
    QObject::connect(&fetch, &SelectionFetch::started,
                     [this, &fetch](FetchGeneration g) {
                       expect(g == fetch.generation(), "started: not current");
                       expect(not started_generation or g > *started_generation,
                              "started: generation not new");
                       started_generation = g;
                       ++started;
                     });
    QObject::connect(
        &fetch, &SelectionFetch::progressed,
        [this](FetchGeneration g, const mov::app::FetchProgress& p) {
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
        &fetch, &SelectionFetch::outcome,
        [this, &selection, &fetch](FetchGeneration g,
                                   const SelectionOutcome& o) {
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
            expect(is_of(selection.station(), f->raw()),
                   "Fetched: not the selected station's");
          }
          if (const auto* r = std::get_if<Restored>(&o)) {
            expect(view::station_of(view::from_saved(
                       r->answer->asked().choice)) == selection.station(),
                   "Restored: not the selected station's");
            expect(not fetch.loading(), "Restored: and still loading");
          }
          outcomes.push_back(o);
          last_generation = g;
        });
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

  int started = 0;
  std::optional<FetchGeneration> started_generation;
  std::vector<mov::app::FetchProgress> progress;
  FetchGeneration progress_generation;
  std::vector<SelectionOutcome> outcomes;
  FetchGeneration last_generation;
  std::vector<std::string> violations;
};

/// A SelectionFetch over a FakeTransport and a ManualTime, with Pensacola
/// and Panama City's catalog installed unless `coops_catalog` is false.
struct Rig {
  explicit Rig(FakeTransport::Script script, NetworkOptions options = {},
               core::Time now = test_now(), bool coops_catalog = true)
      : time{now},
        fake{mov::test::providers::fake_network(
            std::move(script), with_clock(std::move(options), now))} {
    if (coops_catalog) {
      layers.install<Coops>(layer_of<Coops>(coops_stations()));
    }
  }

  static NetworkOptions with_clock(NetworkOptions options, core::Time now) {
    options.clock_start = now;
    return options;
  }

  /// The zero-delay restart's turn.
  void turn() { time.advance(0ms); }
  /// Selects `station` and runs the restart.
  void select(const view::StationRef& station) {
    selection.select(station);
    turn();
  }
  /// Runs the loop until the fetch is not loading.
  [[nodiscard]] bool settle() {
    return mov::test::drive_until([this] { return not fetch->loading(); }, 30s);
  }
  [[nodiscard]] std::size_t aborted() const {
    return fake.log->count(FakeLog::Kind::aborted);
  }
  [[nodiscard]] std::size_t sent() const { return fake.log->requests.size(); }

  mov::test::ManualTime time;
  mov::test::FakeZones zones{{"UTC", "America/Chicago"}};
  mov::test::providers::FakeNetwork fake;
  mov::test::providers::DataProviderSet providers{*fake.network};
  mov::app::Selection selection;
  mov::app::StationLayers layers;
  mov::app::SettingsStore settings{view::UserSettings{}};
  mov::app::DisplaySetting display{settings, zones, time};
  mov::app::SavedAnswers saved;
  mov::app::ProjectLayerListModel projects;
  mov::app::RunPairs pairs{projects, layers};
  mov::app::Query query{selection,
                        {.layers = layers, .pairs = pairs, .saved = saved},
                        time,
                        display};
  std::unique_ptr<SelectionFetch> fetch = std::make_unique<SelectionFetch>(
      mov::app::SelectionFetchSources{
          .selection = selection, .query = query, .saved = saved},
      providers.refs(), time, time);
  Record record{*fetch, selection};
};

/// The fetched value of provider value type V, or null.
template <class V>
const fetch::Fetched<V>* fetched_value(const Record& record) {
  const auto* f = record.last<Fetched>();
  return f == nullptr ? nullptr : std::get_if<fetch::Fetched<V>>(&f->raw());
}

/// Runs the loop until every exchange sent was aborted (a cancelled job
/// aborts its exchanges from the event loop).
[[nodiscard]] bool all_aborted(Rig& rig) {
  return mov::test::drive_until(
      [&] { return rig.aborted() == rig.sent() and rig.fake.log->live == 0; },
      10s);
}

/// Asks the query for `length` until 3 h ago: the providers keep what they
/// fetched of them.
mov::app::Query::RangeOutcome ask_long_over(Rig& rig,
                                            std::chrono::hours length) {
  const auto ms = [](core::Time t) { return t.time_since_epoch().count(); };
  const core::Time end = test_now() - 3h;
  return rig.query.setCustomRange(ms(end - length), ms(end));
}

/// The same for a day, and runs the restart.
void choose_days_long_over(Rig& rig) {
  REQUIRE(ask_long_over(rig, 24h) == mov::app::Query::RangeOutcome::Accepted);
  rig.turn();
}

/// Checks that no job, exchange or stale result is left. A cancelled job
/// ends from the event loop (its watcher's canceled(), then the pool task it
/// may still wait for), and is deleted later.
void check_clean(Rig& rig) {
  CHECK(mov::test::drive_until(
      [&] {
        mov::test::flush_deferred_deletes();
        return rig.fake.log->live == 0 and Network::live_jobs() == 0;
      },
      10s));
  CHECK(rig.fetch->stale_dropped() == 0);
  for (const std::string& violation : rig.record.violations) {
    FAIL_CHECK(violation);
  }
}

}  // namespace

TEST_CASE("CO-OPS: a gauge's observed and predicted water level",
          "[app][selection_fetch]") {
  Rig rig{answer};
  rig.selection.select(pensacola());
  CHECK(rig.record.started == 0);  // the restart waits for the turn
  rig.turn();
  CHECK(rig.record.started == 1);
  CHECK(rig.fetch->loading());
  REQUIRE(rig.settle());
  REQUIRE(rig.record.outcomes.size() == 1);
  const auto* value = fetched_value<mov::providers::CoopsValue>(rig.record);
  REQUIRE(value != nullptr);
  CHECK(std::holds_alternative<core::ObsVsPred>(value->value.data));
  CHECK(rig.sent() == 2);  // the observations and the predictions
  REQUIRE(not rig.record.progress.empty());
  const mov::app::FetchProgress& last = rig.record.progress.back();
  CHECK(last.step == mov::app::FetchStep{.number = 1, .count = 1});
  CHECK(mov::test::must(last.units).done == mov::test::must(last.units).total);
  check_clean(rig);
}

TEST_CASE("NDBC: a buoy's standard-met columns", "[app][selection_fetch]") {
  Rig rig{answer};
  rig.select(buoy());
  REQUIRE(rig.settle());
  const auto* value = fetched_value<mov::providers::NdbcValue>(rig.record);
  REQUIRE(value != nullptr);
  CHECK(not value->value.data.columns().empty());
  check_clean(rig);
}

TEST_CASE("USGS: the site's series, adopted, then the chosen series' data",
          "[app][selection_fetch]") {
  Rig rig{answer};
  int edited = 0;
  QObject::connect(&rig.query, &mov::app::Query::requestEdited,
                   [&] { ++edited; });
  rig.select(river());
  CHECK(rig.query.seriesPending());
  REQUIRE(rig.settle());
  const auto* value = fetched_value<mov::providers::UsgsValue>(rig.record);
  REQUIRE(value != nullptr);
  REQUIRE(std::holds_alternative<core::TimeSeries>(value->value.data));
  CHECK(std::get<core::TimeSeries>(value->value.data).size() == 3);
  // Adopted: the menu is the site's, the default series chosen.
  CHECK(not rig.query.seriesPending());
  CHECK(rig.query.productMenu()->total() > 0);
  CHECK(rig.query.productMenu()->chosenIndex() >= 0);
  // adopt emits no requestEdited: one start, one outcome (§4.1 ★).
  CHECK(edited == 0);
  CHECK(rig.record.started == 1);
  CHECK(rig.record.outcomes.size() == 1);
  const auto urls = rig.fake.log->urls();
  REQUIRE(urls.size() == 3);
  CHECK(urls[0].contains(QStringLiteral("data_type=")));
  CHECK(urls[1].contains(QStringLiteral("parameter_code=00065")));
  CHECK(urls[2].contains(QStringLiteral("collections/continuous/items")));
  // Progress per step: the series 1 of 2, then the data 2 of 2.
  const auto has_step = [&](std::uint8_t number) {
    return std::ranges::any_of(rig.record.progress, [&](const auto& entry) {
      return entry.step == mov::app::FetchStep{.number = number, .count = 2};
    });
  };
  CHECK(has_step(1));
  CHECK(has_step(2));
  check_clean(rig);
}

TEST_CASE("USGS: a site with no continuous series ends NotOffered",
          "[app][selection_fetch]") {
  Rig rig{[](const HttpRequest& r) { return usgs_answer(r, false); }};
  rig.select(river());
  REQUIRE(rig.settle());
  const auto* not_offered = rig.record.last<NotOffered>();
  REQUIRE(not_offered != nullptr);
  CHECK(std::holds_alternative<core::usgs::NotOffered>(not_offered->problem));
  CHECK(rig.sent() == 1);  // the series only
  check_clean(rig);
}

TEST_CASE("what sends nothing ends at once", "[app][selection_fetch]") {
  SECTION("a project station: InMemory; nothing selected: Idle") {
    Rig rig{answer};
    const view::ProjectStationRef project{.layer = view::LayerId{1},
                                          .station = 0};
    rig.select(project);
    const auto* memory = rig.record.last<mov::app::InMemory>();
    REQUIRE(memory != nullptr);
    CHECK(memory->station == project);
    CHECK(rig.record.last<Idle>() == nullptr);
    rig.select(buoy());
    rig.selection.clear();
    rig.turn();
    REQUIRE(rig.record.last<Idle>() != nullptr);
    CHECK(rig.record.started == 1);  // the buoy's, stopped by the clear
    CHECK(rig.record.outcomes.size() == 2);
    check_clean(rig);
  }
  SECTION("a CO-OPS station without a catalog: Unlisted") {
    Rig rig{answer, {}, test_now(), false};
    rig.select(pensacola());
    const auto* unlisted = rig.record.last<Unlisted>();
    REQUIRE(unlisted != nullptr);
    CHECK(unlisted->station.reason == view::UnlistedReason::no_catalog);
    CHECK(rig.sent() == 0);
    CHECK(rig.record.started == 0);
    // The catalog arrives: Query relists the station, requestEdited, and
    // the fetch starts.
    rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
    rig.turn();
    CHECK(rig.record.started == 1);
    REQUIRE(rig.settle());
    CHECK(rig.record.last<Fetched>() != nullptr);
    check_clean(rig);
  }
  SECTION("a range that does not fit: NotOffered") {
    const core::Time edge{std::chrono::milliseconds{-core::max_abs_time_ms}};
    Rig rig{answer, {}, edge};
    rig.select(buoy());
    const auto* not_offered = rig.record.last<NotOffered>();
    REQUIRE(not_offered != nullptr);
    CHECK(std::holds_alternative<core::RangeOutOfBounds>(not_offered->problem));
    CHECK(rig.sent() == 0);
  }
}

TEST_CASE("a selection and a query edit in one turn cost one fetch",
          "[app][selection_fetch]") {
  Rig rig{answer};
  rig.selection.select(pensacola());
  rig.query.chooseRange(0);  // 24 hours
  rig.turn();
  REQUIRE(rig.settle());
  CHECK(rig.record.started == 1);
  CHECK(rig.record.outcomes.size() == 1);
  const auto urls = rig.fake.log->urls();
  REQUIRE(urls.size() == 2);
  CHECK(urls[0].contains(QStringLiteral("begin_date=20260930")));
  check_clean(rig);
}

TEST_CASE("an edit fetches only when its request differs from the one sent",
          "[app][selection_fetch]") {
  Rig rig{answer};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  const std::size_t sent = rig.sent();
  // Custom fixes the 3 days the preset covers now: within the minute of
  // the request sent, the same instants, so the same request.
  SECTION("Custom at the same minute is the request sent: nothing") {
    rig.time.advance(30s);     // the same minute
    rig.query.chooseRange(4);  // Custom
    rig.turn();
    CHECK(rig.record.started == 1);
    CHECK(rig.sent() == sent);
    CHECK(not rig.fetch->loading());
  }
  SECTION("another range is fetched") {
    rig.query.chooseRange(0);
    CHECK(not rig.fetch->loading());  // stopped; restarts in the turn
    rig.turn();
    CHECK(rig.record.started == 2);
    REQUIRE(rig.settle());
    CHECK(rig.record.outcomes.size() == 2);
    CHECK(rig.sent() == sent + 2);
  }
  SECTION("Fetch range on the range here already fetches nothing") {
    rig.query.chooseRange(0);
    rig.turn();
    REQUIRE(rig.settle());
    const qint64 start = rig.query.rangeStartMs().toLongLong();
    const qint64 end = rig.query.rangeEndMs().toLongLong();
    REQUIRE(rig.query.setCustomRange(start, end) ==
            mov::app::Query::RangeOutcome::Accepted);
    rig.turn();
    REQUIRE(rig.settle());
    const int started = rig.record.started;
    REQUIRE(rig.query.setCustomRange(start, end) ==
            mov::app::Query::RangeOutcome::Accepted);
    rig.turn();
    CHECK(rig.record.started == started);
  }
  SECTION("Fetch range on a range past now fetches the newer observations") {
    const qint64 now = rig.query.rangeEndMs().toLongLong();
    constexpr qint64 day = 86'400'000;
    const auto fetch_range = [&] {
      REQUIRE(rig.query.setCustomRange(now - day, now + day) ==
              mov::app::Query::RangeOutcome::Accepted);
      rig.turn();
      REQUIRE(rig.settle());
    };
    fetch_range();
    const auto started = rig.record.started;
    rig.time.advance(1h);
    fetch_range();
    CHECK(rig.record.started == started + 1);
  }
  SECTION("units and zone fetch nothing") {
    rig.display.chooseUnits(1);
    rig.display.chooseQuickZone(1);  // UTC
    rig.turn();
    CHECK(rig.record.started == 1);
    CHECK(rig.record.outcomes.size() == 1);
    CHECK(rig.sent() == sent);
  }
  check_clean(rig);
}

TEST_CASE("reselection stops the fetch in flight at once",
          "[app][selection_fetch]") {
  // CO-OPS never answers; the rest at once.
  Rig rig{[](const HttpRequest& r) {
    return is_coops(r) ? FakeResponse{.when = Hang{}} : answer(r);
  }};
  rig.select(pensacola());
  REQUIRE(mov::test::drive_until(
      [&] { return rig.fake.transport->hanging() > 0; }, 10s));
  const std::size_t coops_sent = rig.sent();
  rig.selection.select(buoy());
  // Stopped before the turn: no CO-OPS result can land for the buoy.
  CHECK(not rig.fetch->loading());
  REQUIRE(
      mov::test::drive_until([&] { return rig.aborted() == coops_sent; }, 10s));
  CHECK(rig.fake.transport->hanging() == 0);
  CHECK(rig.sent() == coops_sent);  // the buoy waits for the turn
  rig.turn();
  REQUIRE(rig.settle());
  CHECK(rig.record.started == 2);
  REQUIRE(rig.record.outcomes.size() == 1);  // the buoy's alone
  CHECK(fetched_value<mov::providers::NdbcValue>(rig.record) != nullptr);
  check_clean(rig);
}

TEST_CASE("Cancel stops the fetch; Retry fetches again",
          "[app][selection_fetch]") {
  bool hang = true;
  Rig rig{[&hang](const HttpRequest& r) {
    return hang ? FakeResponse{.when = Hang{}} : answer(r);
  }};
  rig.select(pensacola());
  REQUIRE(mov::test::drive_until(
      [&] { return rig.fake.transport->hanging() > 0; }, 10s));
  const FetchGeneration fetching = rig.fetch->generation();
  rig.fetch->cancel();
  REQUIRE(rig.record.last<Cancelled>() != nullptr);
  // The outcome is the cancelled fetch's; the fetch has moved on.
  CHECK(rig.record.last_generation == fetching);
  CHECK(rig.fetch->generation() > fetching);
  CHECK(not rig.fetch->loading());
  CHECK(all_aborted(rig));
  rig.fetch->cancel();  // nothing loading: nothing happens
  CHECK(rig.record.outcomes.size() == 1);
  hang = false;
  SECTION("Retry") {
    rig.fetch->ask_network();
    CHECK(rig.record.started == 2);
    REQUIRE(rig.settle());
    CHECK(rig.record.last<Fetched>() != nullptr);
  }
  SECTION("Fetch range, the range it had") {
    // The preset's own instants: the request is the one cancelled.
    REQUIRE(rig.query.setCustomRange(rig.query.rangeStartMs().toLongLong(),
                                     rig.query.rangeEndMs().toLongLong()) ==
            mov::app::Query::RangeOutcome::Accepted);
    rig.turn();
    CHECK(rig.record.started == 2);
    REQUIRE(rig.settle());
    CHECK(rig.record.last<Fetched>() != nullptr);
  }
  check_clean(rig);
}

TEST_CASE("a failed fetch ends Failed; Retry fetches again",
          "[app][selection_fetch]") {
  bool refuse = true;
  Rig rig{[&refuse](const HttpRequest& r) {
    return refuse
               ? json(bytes_of("io/coops/error_datum_not_at_station.json"), 400)
               : answer(r);
  }};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  const auto* failed = rig.record.last<Failed>();
  REQUIRE(failed != nullptr);
  CHECK(std::holds_alternative<mov::io::wire::ServiceError>(
      failed->failure.error));
  refuse = false;
  rig.fetch->ask_network();
  REQUIRE(rig.settle());
  CHECK(rig.record.last<Fetched>() != nullptr);
  CHECK(rig.record.started == 2);
  check_clean(rig);
}

TEST_CASE("a fetch without progress for the stall timeout ends Stalled",
          "[app][selection_fetch]") {
  Rig rig{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; }};
  rig.select(buoy());
  REQUIRE(mov::test::drive_until(
      [&] { return rig.fake.transport->hanging() > 0; }, 10s));
  SECTION("no progress") {
    rig.time.advance(SelectionFetch::stall_timeout - 1s);
    CHECK(rig.fetch->loading());
    rig.time.advance(1s);
    REQUIRE(rig.record.last<Stalled>() != nullptr);
    CHECK(not rig.fetch->loading());
    CHECK(all_aborted(rig));
  }
  SECTION("progress restarts the timer") {
    rig.time.advance(100s);
    REQUIRE(rig.fake.transport->receive(QStringLiteral("ndbc"), 100));
    REQUIRE(mov::test::drive_until(
        [&] { return not rig.record.progress.empty(); }, 10s));
    rig.time.advance(100s);
    CHECK(rig.fetch->loading());
    rig.time.advance(20s);
    CHECK(rig.record.last<Stalled>() != nullptr);
  }
  CHECK(rig.time.active_timers() == 0);
  check_clean(rig);
}

TEST_CASE("USGS: a fetch cancelled in either stage", "[app][selection_fetch]") {
  Rig rig{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; }};
  rig.select(river());
  REQUIRE(mov::test::drive_until(
      [&] { return rig.fake.transport->hanging() > 0; }, 10s));
  rig.fetch->cancel();  // in the series stage
  CHECK(rig.record.last<Cancelled>() != nullptr);
  REQUIRE(all_aborted(rig));
  CHECK(rig.aborted() == 1);
  CHECK(rig.query.seriesPending());
  rig.fetch->ask_network();
  REQUIRE(mov::test::drive_until(
      [&] { return rig.fake.transport->hanging() > 0; }, 10s));
  REQUIRE(rig.fake.transport->complete(
      QStringLiteral("data_type="),
      json(bytes_of("providers/cassettes/usgs_site_series/body1.json"))));
  REQUIRE(mov::test::drive_until([&] { return rig.sent() == 3; }, 10s));
  CHECK(not rig.query.seriesPending());
  CHECK(rig.fetch->loading());
  rig.fetch->cancel();  // in the data stage
  CHECK(rig.record.last<Cancelled>() != nullptr);
  // The series exchange was answered; the data's metadata is aborted.
  CHECK(mov::test::drive_until([&] { return rig.aborted() == 2; }, 10s));
  CHECK(rig.record.outcomes.size() == 2);
  check_clean(rig);
}

TEST_CASE("destroying the fetch cancels the fetch in flight",
          "[app][selection_fetch]") {
  Rig rig{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; }};
  rig.select(pensacola());
  REQUIRE(mov::test::drive_until(
      [&] { return rig.fake.transport->hanging() > 0; }, 10s));
  rig.fetch.reset();
  CHECK(all_aborted(rig));
  mov::test::flush_deferred_deletes();
  CHECK(Network::live_jobs() == 0);
}

TEST_CASE("Cancel in the turn of a selection cancels the restart due",
          "[app][selection_fetch]") {
  Rig rig{answer};
  rig.selection.select(pensacola());
  rig.fetch->cancel();  // the restart is due, nothing is loading yet
  REQUIRE(rig.record.last<Cancelled>() != nullptr);
  rig.turn();
  CHECK(rig.record.started == 0);
  CHECK(rig.sent() == 0);
  rig.fetch->ask_network();
  REQUIRE(rig.settle());
  CHECK(rig.record.last<Fetched>() != nullptr);
  check_clean(rig);
}

TEST_CASE("a started slot that cancels and reselects stops the fetch it began",
          "[app][selection_fetch]") {
  Rig rig{answer};
  bool once = false;
  QObject::connect(rig.fetch.get(), &SelectionFetch::started, [&] {
    if (not once) {
      once = true;
      rig.fetch->cancel();
      rig.selection.select(buoy());
    }
  });
  // The buoy's restart, started by the slot, fires in the same turn.
  rig.select(pensacola());
  REQUIRE(not rig.record.outcomes.empty());
  CHECK(std::holds_alternative<Cancelled>(rig.record.outcomes.front()));
  REQUIRE(rig.settle());
  CHECK(rig.record.outcomes.size() == 2);
  CHECK(rig.record.started == 2);
  CHECK(fetched_value<mov::providers::NdbcValue>(rig.record) != nullptr);
  // The CO-OPS fetch was never sent: begin_stage saw the generation move.
  for (const QString& url : rig.fake.log->urls()) {
    CHECK(not url.contains(QStringLiteral("tidesandcurrents")));
  }
  check_clean(rig);
}

TEST_CASE("an outcome slot that restarts keeps the new fetch cancellable",
          "[app][selection_fetch]") {
  // A cache hit's stage (run when its copy, made on the pool, finishes:
  // usually from the event loop, inside keep() when the copy is first) whose
  // outcome slot edits the range and asks again: the 24-hour request is a job,
  // and pending_ must hold its chain for the reselection to stop it.
  bool hang = false;
  Rig rig{[&hang](const HttpRequest& r) {
    return hang ? FakeResponse{.when = Hang{}} : answer(r);
  }};
  rig.select(pensacola());
  choose_days_long_over(rig);
  REQUIRE(rig.settle());
  rig.select(buoy());
  REQUIRE(rig.settle());
  hang = true;
  bool once = false;
  QObject::connect(rig.fetch.get(), &SelectionFetch::outcome, [&] {
    if (not once) {
      once = true;
      rig.query.chooseRange(0);
      rig.fetch->ask_network();
    }
  });
  const std::size_t warm = rig.sent();
  rig.select(pensacola());  // a cache hit
  REQUIRE(mov::test::drive_until(
      [&] { return rig.fake.transport->hanging() > 0; }, 10s));
  CHECK(once);
  CHECK(rig.fetch->loading());
  const std::size_t hung = rig.sent() - warm;
  rig.selection.select(buoy());
  CHECK(mov::test::drive_until([&] { return rig.aborted() == hung; }, 10s));
  hang = false;
  rig.turn();
  REQUIRE(rig.settle());
  CHECK(rig.record.last<Fetched>() != nullptr);
  check_clean(rig);
}

TEST_CASE("asking the network sends a request, whatever the providers keep",
          "[app][selection_fetch]") {
  const auto station = GENERATE(view::StationRef{pensacola()}, river());
  Rig rig{answer};
  rig.select(station);
  REQUIRE(rig.settle());
  choose_days_long_over(rig);
  REQUIRE(rig.settle());
  const std::size_t sent = rig.sent();
  rig.time.advance(1h);
  rig.fetch->ask_network();
  REQUIRE(rig.settle());
  CHECK(rig.sent() > sent);
  const auto* const newer = rig.record.last<Fetched>();
  REQUIRE(newer != nullptr);
  CHECK(newer->arrived() == rig.time.now());
  check_clean(rig);
}

TEST_CASE("USGS: series from the cache, data a job, then a reselection",
          "[app][selection_fetch]") {
  bool hang = false;
  Rig rig{[&hang](const HttpRequest& r) {
    return hang ? FakeResponse{.when = Hang{}} : answer(r);
  }};
  rig.select(river());
  REQUIRE(rig.settle());
  rig.select(buoy());
  REQUIRE(rig.settle());
  // An hour on: the series key is the site's (a hit), the data's range
  // moved (a job).
  rig.time.advance(1h);
  hang = true;
  const std::size_t sent = rig.sent();
  rig.select(river());
  REQUIRE(mov::test::drive_until(
      [&] { return rig.fake.transport->hanging() > 0; }, 10s));
  CHECK(not rig.query.seriesPending());  // adopted from the cached series
  CHECK(rig.sent() == sent + 1);         // the data's metadata only
  rig.selection.select(buoy());
  CHECK(mov::test::drive_until([&] { return rig.aborted() == 1; }, 10s));
  hang = false;
  rig.turn();
  REQUIRE(rig.settle());
  check_clean(rig);
}

namespace {

/// What the stress chooses its ranges from.
enum class Ranges : std::uint8_t {
  until_now,  ///< the presets, of which the providers keep nothing
  long_over,  ///< a day and two days, which they keep
};

/// Reselects, cancels, retries, and opens another session or shows its answers,
/// `count` times at random moments (0 to 3
/// ms apart; a restart's turn is sometimes skipped, so changes coalesce),
/// then lets the last fetch end.
void stress(Rig& rig, int count, unsigned delay_seed = 0,
            const std::vector<SharedAnswer>& answers = {},
            Ranges ranges = Ranges::until_now) {
  const std::vector<view::StationRef> stations{pensacola(), panama_city(),
                                               buoy(), river()};
  const auto seed = std::random_device{}();
  INFO("action seed " << seed << ", delay seed " << delay_seed);
  std::mt19937 rng{seed};
  std::uniform_int_distribution<std::size_t> which{0, stations.size() - 1};
  std::uniform_int_distribution<int> delay_ms{0, 3};
  std::uniform_int_distribution<int> action{0, 19};
  // Once newer data have come, the session's answer never follows them.
  const QObject context;
  std::vector<view::Question> newer;
  QObject::connect(&rig.saved, &mov::app::SavedAnswers::replaced, &context,
                   [&] { newer.clear(); });
  QObject::connect(rig.fetch.get(), &SelectionFetch::outcome, &context,
                   [&](FetchGeneration, const SelectionOutcome& o) {
                     const auto asked = view::question_of(rig.query.request());
                     if (std::holds_alternative<Fetched>(o) and asked) {
                       newer.push_back(*asked);
                     }
                     if (const auto* const r = std::get_if<Restored>(&o)) {
                       rig.record.expect(
                           not std::ranges::contains(newer, r->answer->asked()),
                           "Restored: over newer data");
                     }
                   });
  int remaining = count;
  QTimer timer;
  timer.setSingleShot(true);
  QObject::connect(&timer, &QTimer::timeout, [&] {
    switch (action(rng)) {
      case 0:
        rig.fetch->cancel();
        break;
      case 1:
        rig.fetch->ask_network();
        break;
      case 2:
        if (ranges == Ranges::long_over) {
          std::ignore = ask_long_over(rig, which(rng) % 2 == 0 ? 24h : 48h);
        } else {
          rig.query.chooseRange(static_cast<int>(which(rng) % 3));
        }
        break;
      case 3:
        rig.saved.replace(which(rng) == 0 ? std::vector<SharedAnswer>{}
                                          : answers);
        break;
      case 4:
        rig.fetch->ask_network();
        rig.fetch->cancel();
        break;
      default:
        rig.selection.select(stations[which(rng)]);
        break;
    }
    if (action(rng) < 16) {
      rig.turn();
    }
    if (--remaining > 0) {
      timer.start(std::chrono::milliseconds{delay_ms(rng)});
    }
  });
  timer.start(0);
  REQUIRE(mov::test::drive_until([&] { return remaining == 0; }, 60s));
  // Whatever the last action left, a retry ends in the selected station's
  // data (Record checks the station).
  rig.fetch->ask_network();
  REQUIRE(rig.settle());
  CHECK(rig.record.last<Fetched>() != nullptr);
  CHECK(rig.record.last_generation == rig.fetch->generation());
  check_clean(rig);
}

/// An answer to what `station` is asked first, over the default range. Its data
/// are empty: the fetch hands it on unread.
SharedAnswer empty_answer(const view::StationRef& station) {
  Rig rig{answer};
  rig.select(station);
  REQUIRE(rig.settle());
  const core::QueryRange range = rig.query.request().range;
  const auto at = core::range_at(range, test_now());
  REQUIRE(at.has_value());
  return std::make_shared<const view::SavedAnswer>(view::SavedAnswerParts{
      .range = mov::test::app::resolved(range, *at),
      .choice = must(view::answered_choice(rig.query.request().station)),
      .fetched = test_now(),
      .name = {},
      .location = mov::test::app::kept_place(),
      .inputs = {}});
}

}  // namespace

TEST_CASE("the selection's fetch reselected at random points: jobs",
          "[.][stress][app][selection_fetch]") {
  // No cache: every fetch is a job. Answers come 0 to 2 ms after the
  // request, so a change lands while an exchange is in flight, while a
  // parse or merge runs on the pool, between the USGS stages, and after
  // the job finished.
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

TEST_CASE("the selection's fetch reselected at random points: cache hits",
          "[.][stress][app][selection_fetch]") {
  // Each station's requests fetched once first: then every fetch but a retry
  // is a cache hit, finished on the Network's thread.
  Rig rig{answer};
  for (const auto& station : {pensacola(), panama_city(), buoy(), river()}) {
    rig.select(station);
    REQUIRE(rig.settle());
    for (const auto length : {48h, 24h}) {
      REQUIRE(ask_long_over(rig, length) ==
              mov::app::Query::RangeOutcome::Accepted);
      rig.turn();
      REQUIRE(rig.settle());
    }
  }
  rig.record.outcomes.clear();
  stress(rig, 400, 0, {}, Ranges::long_over);
  const auto is_hit = [](const SelectionOutcome& o) {
    const auto* const f = std::get_if<Fetched>(&o);
    return f != nullptr and
           std::visit([](const auto& v) { return v.cached_at.has_value(); },
                      f->raw());
  };
  CHECK(std::ranges::count_if(rig.record.outcomes, is_hit) >= 20);
}

TEST_CASE("the selection's fetch reselected at random points: a session",
          "[.][stress][app][selection_fetch]") {
  // Some stations have an answer, which a New, an Open and a Retry take and
  // give at any point of a fetch.
  const std::vector<SharedAnswer> answers{
      empty_answer(pensacola()), empty_answer(river()), empty_answer(buoy())};
  const auto delay_seed = std::random_device{}();
  std::mt19937 delays{delay_seed};
  Rig rig{[&](const HttpRequest& r) {
            FakeResponse response = answer(r);
            response.when = std::chrono::milliseconds{
                std::uniform_int_distribution<int>{0, 2}(delays)};
            return response;
          },
          NetworkOptions{.cache_bytes = 0}};
  stress(rig, 400, delay_seed, answers);
}

TEST_CASE("a saved answer ends a fetch at every point of it",
          "[app][selection_fetch][saved_answers]") {
  const SharedAnswer level = empty_answer(pensacola());
  const SharedAnswer gage = empty_answer(river());
  Rig rig{hang};
  const auto restored = [&rig] {
    const auto* const r = rig.record.last<Restored>();
    return r != nullptr ? r->answer : nullptr;
  };
  SECTION("before it starts") {
    rig.saved.replace({level});
    rig.select(pensacola());
    CHECK(restored() == level);
    CHECK(rig.record.outcomes.size() == 1);
    CHECK(rig.record.started == 0);
    CHECK_FALSE(rig.fetch->loading());
  }
  SECTION("in flight: the session opened meanwhile") {
    rig.select(pensacola());
    REQUIRE(mov::test::drive_until([&] { return rig.sent() > 0; }, 10s));
    rig.saved.replace({level});
    CHECK(rig.record.outcomes.empty());
    rig.turn();
    CHECK(restored() == level);
    CHECK(rig.record.outcomes.size() == 1);
  }
  SECTION("a site's series on their way") {
    rig.select(river());
    REQUIRE(mov::test::drive_until([&] { return rig.sent() > 0; }, 10s));
    rig.saved.replace({gage});
    // The session has them: nothing more is waited for.
    rig.turn();
    CHECK(restored() == gage);
    CHECK_FALSE(rig.fetch->loading());
  }
  SECTION("a retry, then cancelled") {
    rig.saved.replace({level});
    rig.select(pensacola());
    rig.fetch->ask_network();
    CHECK(rig.fetch->loading());
    CHECK(rig.fetch->asks_again());
    rig.fetch->cancel();
    CHECK(rig.record.outcomes.size() == 2);
    CHECK(restored() == level);
    // Nothing is left to cancel.
    rig.fetch->cancel();
    CHECK(rig.record.outcomes.size() == 2);
  }
  SECTION("an edit there and back in one turn") {
    rig.saved.replace({level});
    rig.select(pensacola());
    rig.query.chooseDatum(0);
    CHECK(rig.record.outcomes.size() == 1);
    rig.query.start_with(view::from_saved(level->asked().choice));
    rig.turn();
    CHECK(restored() == level);
    CHECK(rig.record.outcomes.size() == 2);
    CHECK(rig.sent() == 0);
  }
  check_clean(rig);
}

TEST_CASE("a slot of Restored goes on at once",
          "[app][selection_fetch][saved_answers]") {
  const SharedAnswer level = empty_answer(pensacola());
  const SharedAnswer waves = empty_answer(buoy());
  const SharedAnswer gage = empty_answer(river());
  // Of a selection, and of a retry that is cancelled.
  const bool from_cancel = GENERATE(false, true);
  // The site's answer comes with its series, which the query adopts first.
  const bool of_site = GENERATE(false, true);
  const view::StationRef station = of_site ? river() : pensacola();
  const SharedAnswer answered = of_site ? gage : level;
  INFO("from cancel " << from_cancel << ", of the site " << of_site);
  Rig rig{hang};
  rig.saved.replace({level, waves, gage});
  if (from_cancel) {
    rig.select(station);
    rig.fetch->ask_network();
    REQUIRE(rig.fetch->loading());
  }
  const std::size_t before = rig.record.outcomes.size();
  std::function<void()> act;
  const QObject context;
  QObject::connect(rig.fetch.get(), &SelectionFetch::outcome, &context, [&] {
    if (act) {
      std::exchange(act, {})();
    }
  });
  const auto give = [&] {
    if (from_cancel) {
      rig.fetch->cancel();
    } else {
      rig.select(station);
    }
    REQUIRE(act == nullptr);
  };
  const auto restored = [&rig] {
    const auto* const r = rig.record.last<Restored>();
    return r != nullptr ? r->answer : nullptr;
  };
  SECTION("Retry") {
    act = [&] { rig.fetch->ask_network(); };
    give();
    CHECK(rig.record.outcomes.size() == before + 1);
    CHECK(rig.fetch->loading());
    // It asks the network: the answer is not given again by itself.
    rig.turn();
    CHECK(rig.fetch->loading());
    rig.fetch->cancel();
    CHECK(restored() == answered);
  }
  SECTION("another selection") {
    act = [&] { rig.selection.select(buoy()); };
    give();
    rig.turn();
    CHECK(restored() == waves);
    CHECK(rig.record.outcomes.size() == before + 2);
  }
  SECTION("Cancel: nothing is under way") {
    act = [&] { rig.fetch->cancel(); };
    give();
    rig.turn();
    CHECK(restored() == answered);
    CHECK(rig.record.outcomes.size() == before + 1);
  }
  SECTION("another session, which has none") {
    act = [&] { rig.saved.replace({}); };
    give();
    rig.turn();
    CHECK(rig.fetch->loading());
    rig.fetch->cancel();
    CHECK(rig.record.last<Cancelled>() != nullptr);
  }
  check_clean(rig);
}

TEST_CASE("which fetch asks for what is shown again",
          "[app][selection_fetch][saved_answers]") {
  const SharedAnswer level = empty_answer(pensacola());
  bool refused = false;
  Rig rig{[&refused](const HttpRequest& r) {
    return refused ? json("no", 403) : answer(r);
  }};
  rig.select(pensacola());
  CHECK_FALSE(rig.fetch->asks_again());
  REQUIRE(rig.settle());
  rig.fetch->ask_network();
  CHECK(rig.fetch->asks_again());
  REQUIRE(rig.settle());
  SECTION("not another datum, nor the first one after it") {
    rig.query.chooseDatum(0);
    rig.turn();
    CHECK_FALSE(rig.fetch->asks_again());
    rig.query.start_with(view::from_saved(level->asked().choice));
    rig.turn();
    CHECK_FALSE(rig.fetch->asks_again());
  }
  SECTION("not another selection") {
    rig.select(buoy());
    CHECK_FALSE(rig.fetch->asks_again());
  }
  SECTION("a fetch in vain of what is not shown gives the saved answer") {
    rig.select(buoy());
    REQUIRE(rig.settle());
    refused = true;
    rig.saved.replace({level});
    rig.selection.select(pensacola());
    rig.fetch->ask_network();  // in the same turn: the answer was not given yet
    REQUIRE(rig.settle());
    const auto* const r = rig.record.last<Restored>();
    REQUIRE(r != nullptr);
    CHECK(r->answer == level);
  }
  check_clean(rig);
}

TEST_CASE("a catalog that lands during a retry",
          "[app][selection_fetch][saved_answers]") {
  const SharedAnswer level = empty_answer(pensacola());
  Rig rig{answer, {}, test_now(), false};
  rig.saved.replace({level});
  rig.select(pensacola());
  REQUIRE(rig.record.last<Restored>() != nullptr);
  rig.fetch->ask_network();
  // Without a list nobody can be asked: it is said, and the answer that is
  // shown stays.
  CHECK(rig.record.last<Unlisted>() != nullptr);
  CHECK(rig.fetch->asks_again());
  // The user still waits for newer data: the list does not bring the old ones.
  rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
  rig.turn();
  CHECK(rig.fetch->loading());
  REQUIRE(rig.settle());
  CHECK(rig.record.last<Fetched>() != nullptr);
  CHECK(rig.saved.find(level->asked()) == nullptr);
  check_clean(rig);
}

TEST_CASE("Fetch asks for what a saved answer did not reach",
          "[app][selection_fetch][saved_answers]") {
  const SharedAnswer level = empty_answer(pensacola());
  const auto over = [&level](core::Time begin, core::Time end) {
    return mov::test::app::changed(level, [&](view::SavedAnswerParts& a) {
      const core::TimeRange at = mov::test::providers::span(begin, end);
      a.range = mov::test::app::resolved(core::Between{.range = at}, at);
    });
  };
  const auto ask = [](Rig& rig, const SharedAnswer& kept) {
    rig.saved.replace({kept});
    rig.selection.select(pensacola());
    const auto set = [&] {
      return rig.query.setCustomRange(
          kept->parts().range.at().begin().time_since_epoch().count(),
          kept->parts().range.at().end().time_since_epoch().count());
    };
    REQUIRE(set() == mov::app::Query::RangeOutcome::Accepted);
    rig.turn();
    REQUIRE(rig.record.last<Restored>() != nullptr);
    // The same range, applied again.
    static_cast<void>(set());
    rig.turn();
  };
  Rig rig{hang};
  SECTION("over before it was fetched: here") {
    ask(rig, over(test_now() - 48h, test_now() - 24h));
    CHECK_FALSE(rig.fetch->loading());
    CHECK(rig.record.started == 0);
  }
  SECTION("past the time it was fetched") {
    ask(rig, over(test_now() - 24h, test_now() + 24h));
    CHECK(rig.fetch->loading());
    CHECK(rig.fetch->asks_again());
    rig.fetch->cancel();
    CHECK(rig.record.last<Restored>() != nullptr);
  }
  check_clean(rig);
}

TEST_CASE("a station selected again has its latest data until the update",
          "[app][selection_fetch]") {
  // The instants of "the latest days" are others by then. The Network's clock
  // goes on by itself, for the host's spacing, and the test moves it further.
  const auto passed = std::make_shared<std::chrono::milliseconds>(0);
  const auto steady = [passed] {
    return std::chrono::steady_clock::now() + *passed;
  };
  Rig rig{answer,
          NetworkOptions{
              .clock_sources =
                  {.wall =
                       [steady, start = steady()] {
                         return test_now() +
                                std::chrono::floor<std::chrono::milliseconds>(
                                    steady() - start);
                       },
                   .steady = steady},
              .update_interval = 15min}};
  const auto pass = [&](std::chrono::minutes time) {
    *passed += time;
    rig.time.advance(time);
  };
  const auto ask = [&] {
    rig.select(pensacola());
    REQUIRE(rig.settle());
    REQUIRE(rig.record.last<Fetched>() != nullptr);
  };
  ask();
  const std::size_t once = rig.sent();
  CHECK(once > 0);
  rig.selection.clear();
  pass(3min);
  ask();
  CHECK(rig.sent() == once);
  rig.selection.clear();
  pass(12min);
  ask();
  CHECK(rig.sent() == 2 * once);
}
