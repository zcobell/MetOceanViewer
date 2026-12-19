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
#include <chrono>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "mov/app/query.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/selection_fetch.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/wire/service.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

namespace {

using mov::app::Cancelled;
using mov::app::Failed;
using mov::app::Fetched;
using mov::app::FetchGeneration;
using mov::app::FetchOutcome;
using mov::app::Idle;
using mov::app::NotOffered;
using mov::app::SelectionFetch;
using mov::app::Stalled;
using mov::app::Unlisted;
using mov::providers::Network;
using mov::providers::NetworkOptions;
using mov::test::app::catalog_of;
using mov::test::app::catalog_text;
using mov::test::app::Coops;
using mov::test::app::layer_of;
using mov::test::app::Ndbc;
using mov::test::app::ref;
using mov::test::app::Usgs;
using mov::test::providers::at;
using mov::test::providers::FakeAnswer;
using mov::test::providers::FakeLog;
using mov::test::providers::FakeResponse;
using mov::test::providers::FakeTransport;
using mov::test::providers::Hang;
using mov::test::providers::HttpRequest;
namespace core = mov::core;
namespace fetch = mov::fetch;
namespace view = mov::view;
using namespace std::chrono_literals;

/// The tests' clock: NDBC's realtime2 file and the USGS series cover the
/// day before it.
core::Time test_now() { return at(std::chrono::year{2026} / 10 / 1, 3h); }

/// Pensacola (a gauge with predictions: observed against predicted) and
/// Panama City (prediction-only).
std::shared_ptr<const mov::io::CoopsCatalog> coops_stations() {
  return catalog_of<Coops>(catalog_text("noaa_coops", R"(
{"id": "8729840", "name": "Pensacola", "lon": -87.2112, "lat": 30.4044,
 "coops": {"observed": ["six_minute", "hourly"],
           "predictions": "any_interval",
           "datums_offered": ["MHHW", "MSL", "MLLW", "NAVD88"],
           "datums": {"MHHW": 0.195, "MLLW": -0.188, "NAVD88": -0.09}}},
{"id": "8729108", "name": "Panama City", "lon": -85.6669, "lat": 30.1523,
 "coops": {"predictions": "any_interval"}})"));
}

const auto pensacola = [] { return ref<Coops>("8729840"); };
const auto panama_city = [] { return ref<Coops>("8729108"); };
const auto buoy = [] { return ref<Ndbc>("41002"); };
const auto river = [] { return ref<Usgs>("USGS-01646500"); };

QByteArray bytes_of(const std::string& fixture) {
  return QByteArray::fromStdString(
      mov::test::read_bytes(mov::test::fixture(fixture)));
}

FakeResponse json(QByteArray body, int status = 200) {
  return FakeResponse{
      .what = FakeAnswer{.status = status, .body = std::move(body)}};
}

/// CO-OPS: three six-minute values from the request's first hour, as
/// observations or as predictions.
FakeResponse coops_answer(const HttpRequest& r) {
  const QUrlQuery query{r.url};
  const QString begin =
      query.queryItemValue(QStringLiteral("begin_date"), QUrl::FullyDecoded);
  const std::string hour = (begin.left(4) + "-" + begin.mid(4, 2) + "-" +
                            begin.mid(6, 2) + begin.mid(8, 3))
                               .toStdString();
  const bool predictions = query.queryItemValue(QStringLiteral("product")) ==
                           QStringLiteral("predictions");
  std::string body = predictions ? R"({"predictions":[)"
                                 : R"({"metadata":{"id":"8729840"},"data":[)";
  for (int i = 0; i < 3; ++i) {
    const std::string t = std::format("{}:{:02}", hour, 6 * i);
    body += std::format(R"({}{{"t":"{}","v":"0.{}"{}}})", i == 0 ? "" : ",", t,
                        i + 1,
                        predictions ? "" : R"(,"s":"0","f":"0,0,0,0","q":"v")");
  }
  return json(QByteArray::fromStdString(body + "]}"));
}

/// USGS: the site's recorded series, the gage height's metadata, three
/// values. `continuous` false: a site with only a daily series.
FakeResponse usgs_answer(const HttpRequest& r, bool continuous = true) {
  const QString url = r.url.toString();
  if (url.contains(QStringLiteral("data_type="))) {
    if (continuous) {
      return json(bytes_of("providers/cassettes/usgs_site_series/body1.json"));
    }
    return json(R"({"type":"FeatureCollection","features":[
{"type":"Feature","id":"2cf409b0d9694c01828f5d4ff14586a5","geometry":null,
 "properties":{"id":"2cf409b0d9694c01828f5d4ff14586a5","parameter_code":"00060",
  "parameter_name":"Discharge","statistic_id":"00003","primary":"Primary",
  "unit_of_measure":"ft^3/s","begin":"1930-03-01T05:00:00+00:00",
  "end":"2026-10-14T04:00:00+00:00","sublocation_identifier":null,
  "web_description":null}}],"numberReturned":1,"links":[]})");
  }
  if (url.contains(QStringLiteral("combined-metadata"))) {
    return json(R"({"type":"FeatureCollection","features":[
{"type":"Feature","id":"8a83eb3a3cbc4087b0c201cf07c0c76d","geometry":null,
 "properties":{"id":"8a83eb3a3cbc4087b0c201cf07c0c76d","parameter_code":"00065",
  "parameter_name":"Gage height","statistic_id":"00011","primary":"Primary",
  "unit_of_measure":"ft","begin":"2007-10-01T05:00:00+00:00",
  "end":"2026-10-15T09:50:00+00:00","sublocation_identifier":null,
  "web_description":null}}],"numberReturned":1,"links":[]})");
  }
  QByteArray body = R"({"type":"FeatureCollection","features":[)";
  for (int i = 0; i < 3; ++i) {
    body +=
        std::format(
            R"({}{{"type":"Feature","id":"v{}","geometry":null,"properties":{{"time":"2026-09-30T12:{:02}:00+00:00","value":"3.{}","approval_status":"Provisional","qualifier":null}}}})",
            i == 0 ? "" : ",", i, 15 * i, i)
            .c_str();
  }
  return json(body + R"(],"numberReturned":3,"links":[]})");
}

/// NDBC: the recorded September file and realtime2; any other file is
/// absent.
FakeResponse ndbc_answer(const HttpRequest& r) {
  const QString url = r.url.toString();
  const auto text = [](const std::string& fixture) {
    return FakeResponse{.what = FakeAnswer{.body = bytes_of(fixture),
                                           .content_type = "text/plain"}};
  };
  if (url.endsWith(QStringLiteral("realtime2/41002.txt"))) {
    return text("providers/cassettes/ndbc_latest_month/body3.txt");
  }
  if (url.endsWith(QStringLiteral("stdmet/Sep/41002.txt"))) {
    return text("providers/cassettes/ndbc_latest_month/body2.txt");
  }
  return FakeResponse{.what = FakeAnswer{.status = 404,
                                         .body = "Not Found",
                                         .content_type = "text/html"}};
}

bool is_coops(const HttpRequest& r) {
  return r.url.host() == QStringLiteral("api.tidesandcurrents.noaa.gov");
}
bool is_usgs(const HttpRequest& r) {
  return r.url.host() == QStringLiteral("api.waterdata.usgs.gov");
}

/// Every provider answered at once.
FakeResponse answer(const HttpRequest& r) {
  if (is_coops(r)) {
    return coops_answer(r);
  }
  if (is_usgs(r)) {
    return usgs_answer(r);
  }
  return ndbc_answer(r);
}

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
        [this](FetchGeneration g, mov::app::FetchStep step, fetch::Progress p) {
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
        &fetch, &SelectionFetch::outcome,
        [this, &selection](FetchGeneration g, const FetchOutcome& o) {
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
            expect(is_of(selection.current(), f->raw()),
                   "Fetched: not the selected station's");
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
  std::vector<std::pair<mov::app::FetchStep, fetch::Progress>> progress;
  FetchGeneration progress_generation;
  std::vector<FetchOutcome> outcomes;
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
  mov::providers::CoopsProvider coops{*fake.network};
  mov::providers::UsgsProvider usgs{*fake.network};
  mov::providers::NdbcProvider ndbc{*fake.network};
  mov::app::Selection selection;
  mov::app::StationLayers layers;
  mov::app::Query query{selection, layers, time, zones, view::DisplayChoice{}};
  std::unique_ptr<SelectionFetch> fetch = std::make_unique<SelectionFetch>(
      selection, query,
      mov::app::FetchProviders{.coops = coops, .usgs = usgs, .ndbc = ndbc},
      time, time);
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
  const auto& [step, last] = rig.record.progress.back();
  CHECK(step == mov::app::FetchStep{.number = 1, .count = 1});
  CHECK(last.done == last.total);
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
  CHECK(not rig.query.productNames().isEmpty());
  CHECK(rig.query.productIndex() >= 0);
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
      return entry.first == mov::app::FetchStep{.number = number, .count = 2};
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
  SECTION("nothing selected, or a project station: Idle") {
    Rig rig{answer};
    rig.select(
        view::ProjectStationRef{.layer = view::LayerId{1}, .station = 0});
    REQUIRE(rig.record.last<Idle>() != nullptr);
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
  rig.query.chooseRange(1);  // 3 days
  rig.turn();
  REQUIRE(rig.settle());
  CHECK(rig.record.started == 1);
  CHECK(rig.record.outcomes.size() == 1);
  const auto urls = rig.fake.log->urls();
  REQUIRE(urls.size() == 2);
  CHECK(urls[0].contains(QStringLiteral("begin_date=20260928")));
  check_clean(rig);
}

TEST_CASE("an edit fetches only when its request differs from the one sent",
          "[app][selection_fetch]") {
  Rig rig{answer};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  const std::size_t sent = rig.sent();
  // Custom fixes the 24 hours the preset covers now: within the minute of
  // the request sent, the same instants, so the same request.
  SECTION("Custom at the same minute is the request sent: nothing") {
    rig.time.advance(30s);  // the same minute
    rig.query.chooseRange(3);
    rig.turn();
    CHECK(rig.record.started == 1);
    CHECK(rig.sent() == sent);
    CHECK(not rig.fetch->loading());
  }
  SECTION("another range is fetched") {
    rig.query.chooseRange(1);
    CHECK(not rig.fetch->loading());  // stopped; restarts in the turn
    rig.turn();
    CHECK(rig.record.started == 2);
    REQUIRE(rig.settle());
    CHECK(rig.record.outcomes.size() == 2);
    CHECK(rig.sent() == sent + 2);
  }
  SECTION("units and zone fetch nothing") {
    rig.zones.release();
    REQUIRE(mov::test::drive_until(
        [&] { return rig.query.zoneNames().size() > 1; }, 10s));
    rig.query.chooseUnits(1);
    rig.query.chooseZone(1);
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
  rig.fetch->retry();
  CHECK(rig.record.started == 2);
  REQUIRE(rig.settle());
  CHECK(rig.record.last<Fetched>() != nullptr);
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
  rig.fetch->retry();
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
  rig.fetch->retry();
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
  rig.fetch->retry();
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
  // A cache hit's stage (run from the Network's finish; a provider's head
  // never finishes before keep(), so no stage runs inside it) whose
  // outcome slot edits the range and retries: the 3-day request is a job,
  // and pending_ must hold its chain for the reselection to stop it.
  bool hang = false;
  Rig rig{[&hang](const HttpRequest& r) {
    return hang ? FakeResponse{.when = Hang{}} : answer(r);
  }};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  hang = true;
  bool once = false;
  QObject::connect(rig.fetch.get(), &SelectionFetch::outcome, [&] {
    if (not once) {
      once = true;
      rig.query.chooseRange(1);
      rig.fetch->retry();
    }
  });
  const std::size_t warm = rig.sent();
  rig.fetch->retry();  // a cache hit
  REQUIRE(mov::test::drive_until(
      [&] { return rig.fake.transport->hanging() > 0; }, 10s));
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

/// Reselects, cancels and retries `count` times at random moments (0 to 3
/// ms apart; a restart's turn is sometimes skipped, so changes coalesce),
/// then lets the last fetch end.
void stress(Rig& rig, int count, unsigned delay_seed = 0) {
  const std::vector<view::StationRef> stations{pensacola(), panama_city(),
                                               buoy(), river()};
  const auto seed = std::random_device{}();
  INFO("action seed " << seed << ", delay seed " << delay_seed);
  std::mt19937 rng{seed};
  std::uniform_int_distribution<std::size_t> which{0, stations.size() - 1};
  std::uniform_int_distribution<int> delay_ms{0, 3};
  std::uniform_int_distribution<int> action{0, 19};
  int remaining = count;
  QTimer timer;
  timer.setSingleShot(true);
  QObject::connect(&timer, &QTimer::timeout, [&] {
    switch (action(rng)) {
      case 0:
        rig.fetch->cancel();
        break;
      case 1:
        rig.fetch->retry();
        break;
      case 2:
        rig.query.chooseRange(static_cast<int>(which(rng) % 3));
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
  rig.fetch->retry();
  REQUIRE(rig.settle());
  CHECK(rig.record.last<Fetched>() != nullptr);
  CHECK(rig.record.last_generation == rig.fetch->generation());
  check_clean(rig);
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
  // Each station's default request fetched once first: then nearly every
  // fetch is a cache hit, finished on the Network's thread.
  Rig rig{answer};
  for (const auto& station : {pensacola(), panama_city(), buoy(), river()}) {
    rig.select(station);
    REQUIRE(rig.settle());
  }
  stress(rig, 400);
}
