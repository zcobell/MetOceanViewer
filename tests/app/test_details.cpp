// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Details panel's view-model (mov/app/details.hpp; docs/gui-design.md
// §4.4, §4.7, §8): state() for each of the selection fetch's outcomes, the
// display made on the pool and made again for other units and zones without
// a refetch, Cancel showing the last data again, and the projection QML
// reads (kind, header, messages, progress, the two list models).

#include <QDateTime>
#include <QModelIndex>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <QUrl>
#include <QUrlQuery>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "catalog_test_support.hpp"
#include "mov/app/details.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/selection_fetch.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/time.hpp"
#include "mov/io/file_type.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"

namespace {

using mov::app::Details;
using mov::app::Ready;
using mov::test::app::Coops;
using mov::test::app::coops_stations;
using mov::test::app::layer_of;
using mov::test::app::Ndbc;
using mov::test::app::ref;
using mov::test::app::test_now;
using mov::test::app::Usgs;
using mov::test::providers::answer;
using mov::test::providers::bytes_of;
using mov::test::providers::FakeResponse;
using mov::test::providers::FakeTransport;
using mov::test::providers::Hang;
using mov::test::providers::HttpRequest;
using mov::test::providers::json;
using mov::test::providers::usgs_answer;
namespace view = mov::view;
using namespace std::chrono_literals;

const auto pensacola = [] { return ref<Coops>("8729840"); };
const auto buoy = [] { return ref<Ndbc>("41002"); };
const auto river = [] { return ref<Usgs>("USGS-01646500"); };

/// Details over a SelectionFetch, a FakeTransport and a ManualTime, with
/// Pensacola's catalog installed unless `coops_catalog` is false.
struct Rig {
  explicit Rig(FakeTransport::Script script, bool coops_catalog = true)
      : time{test_now()},
        fake{mov::test::providers::fake_network(
            std::move(script),
            mov::providers::NetworkOptions{.clock_start = test_now()})} {
    if (coops_catalog) {
      layers.install<Coops>(layer_of<Coops>(coops_stations()));
    }
  }

  /// Selects `station` and runs the zero-delay restart.
  void select(const view::StationRef& station) {
    selection.select(station);
    time.advance(0ms);
  }
  /// Runs the loop until Details leaves Loading.
  [[nodiscard]] bool settle() {
    return mov::test::drive_until(
        [this] { return details.kind() != Details::Kind::Loading; }, 30s);
  }
  [[nodiscard]] std::size_t sent() const { return fake.log->requests.size(); }

  [[nodiscard]] QString series_role(int row, int role) {
    const mov::app::SeriesListModel& model = *details.series();
    return model.data(model.index(row), role).toString();
  }
  [[nodiscard]] QStringList stat_values() {
    const mov::app::StatListModel& model = *details.stats();
    QStringList values;
    for (int row = 0; row < model.rowCount({}); ++row) {
      values.push_back(
          model.data(model.index(row), mov::app::StatListModel::ValueRole)
              .toString());
    }
    return values;
  }

  mov::test::ManualTime time;
  mov::test::FakeZones zones{{"UTC", "America/Chicago"}};
  mov::test::providers::FakeNetwork fake;
  mov::test::providers::DataProviderSet providers{*fake.network};
  mov::app::Selection selection;
  mov::app::StationLayers layers;
  mov::app::ProjectLayerListModel projects;
  mov::app::SettingsStore settings{view::UserSettings{}};
  mov::app::DisplaySetting display{settings, zones, time};
  mov::app::Query query{selection, layers, time, display};

  /// The display inputs now.
  [[nodiscard]] mov::app::DisplayInputs inputs() const {
    return mov::app::display_inputs(display.choice(), query.request().station);
  }

  /// Sets the display zone setting to `id`.
  void set_zone(std::string_view id) {
    settings.update([zone = *view::ZoneId::make(id)](view::UserSettings& s) {
      s.preferences.display.zone = zone;
    });
  }
  mov::app::SelectionFetch fetch{selection, query, providers.refs(), time,
                                 time};
  Details details{{.selection = selection, .query = query, .display = display},
                  fetch,
                  {.catalogs = layers, .projects = projects},
                  time,
                  time};
};

using Role = mov::app::SeriesListModel::Role;

}  // namespace

TEST_CASE("a gauge's data: Loading, then Ready with its series and tiles",
          "[app][details]") {
  Rig rig{answer};
  CHECK(std::holds_alternative<mov::app::Empty>(rig.details.state()));
  rig.select(pensacola());
  CHECK(rig.details.kind() == Details::Kind::Loading);
  CHECK(rig.details.loadingTitle() ==
        QStringLiteral("Fetching data from NOAA CO-OPS"));
  REQUIRE(rig.settle());
  const auto* ready = std::get_if<Ready>(&rig.details.state());
  REQUIRE(ready != nullptr);
  CHECK(ready->station == pensacola());
  CHECK(ready->request == rig.query.request());
  CHECK(ready->inputs == rig.inputs());

  // The header.
  CHECK(rig.details.sourceName() == QStringLiteral("NOAA CO-OPS"));
  CHECK(rig.details.sourceToken() == QStringLiteral("noaa_coops"));
  CHECK(rig.details.stationName() == QStringLiteral("Pensacola"));
  CHECK(rig.details.stationId() == QStringLiteral("8729840"));
  CHECK(rig.details.stationType() == QStringLiteral("Water level"));
  CHECK(rig.details.position() == QStringLiteral("30.404° N, 87.211° W"));

  // Observed, predicted and their residual (hidden), at MLLW.
  const mov::app::SeriesListModel& series = *rig.details.series();
  REQUIRE(series.rowCount({}) == 3);
  CHECK(rig.series_role(0, Role::LabelRole) == QStringLiteral("Observed"));
  CHECK(rig.series_role(1, Role::LabelRole) == QStringLiteral("Predicted"));
  CHECK(rig.series_role(2, Role::LabelRole) == QStringLiteral("Residual"));
  CHECK(rig.series_role(0, Role::QuantityRole) ==
        QStringLiteral("water_level"));
  CHECK(rig.series_role(0, Role::UnitRole) == QStringLiteral("m"));
  CHECK(rig.series_role(0, Role::DatumRole) == QStringLiteral("MLLW"));
  CHECK(rig.series_role(2, Role::DatumRole).isEmpty());
  // Tokens.seriesColors: observed, predicted, residual.
  CHECK(series.data(series.index(1), Role::ColorRole).toInt() == 1);
  CHECK(series.data(series.index(2), Role::ColorRole).toInt() == 2);
  const mov::app::StatListModel& tiles = *rig.details.stats();
  CHECK(
      tiles.data(tiles.index(2), mov::app::StatListModel::SwatchRole).toInt() ==
      2);
  CHECK(series.data(series.index(0), Role::VisibleRole).toBool());
  CHECK_FALSE(series.data(series.index(2), Role::VisibleRole).toBool());
  CHECK(series.series().size() == 3);

  CHECK(rig.stat_values() == QStringList{QStringLiteral("0.30 m"),
                                         QStringLiteral("0.30 m"),
                                         QStringLiteral("0.00 m")});
  CHECK(rig.details.seriesTitle() == QStringLiteral("Water level"));
  CHECK(rig.details.unitLine() == QStringLiteral("m above MLLW"));
  CHECK(rig.details.summary() == QStringLiteral("3 values · 6-min interval"));
  CHECK_FALSE(rig.details.canRetry());
  CHECK(rig.details.messageTitle().isEmpty());

  // The fetch's age, worded again as time passes.
  CHECK(rig.details.fetchAge() == QStringLiteral("Updated just now"));
  int aged = 0;
  QObject::connect(&rig.details, &Details::fetchAgeChanged, [&] { ++aged; });
  rig.time.advance(5min);
  CHECK(aged > 0);
  CHECK(rig.details.fetchAge() == QStringLiteral("Updated 5 min ago"));
  rig.time.advance(2h);
  CHECK(rig.details.fetchAge() == QStringLiteral("Updated 2 h ago"));
  rig.time.advance(std::chrono::days{3});
  CHECK(rig.details.fetchAge() == QStringLiteral("Updated 3 days ago"));
}

TEST_CASE("a water level range past now is predictions past the observations",
          "[app][details]") {
  // Decision 121. As the API answers: predictions for the whole range, the
  // observations up to now, or "no data" (HTTP 200) for a range after it.
  const auto script = [](const HttpRequest& r) {
    const QUrlQuery query{r.url};
    const auto time_of = [&query](const char* name) {
      QDateTime t = QDateTime::fromString(
          query.queryItemValue(QString::fromLatin1(name), QUrl::FullyDecoded),
          QStringLiteral("yyyyMMdd HH:mm"));
      t.setTimeZone(QTimeZone::utc());
      return t;
    };
    const bool predictions = query.queryItemValue(QStringLiteral("product")) ==
                             QStringLiteral("predictions");
    const QDateTime now = QDateTime::fromMSecsSinceEpoch(
        test_now().time_since_epoch().count(), QTimeZone::utc());
    const QDateTime end =
        predictions ? time_of("end_date") : std::min(time_of("end_date"), now);
    QStringList rows;
    for (QDateTime t = time_of("begin_date"); t <= end; t = t.addSecs(3600)) {
      // The predictions rise all along: their peak is the last.
      rows.push_back(
          QStringLiteral(R"({"t":"%1","v":"%2"%3})")
              .arg(t.toString(QStringLiteral("yyyy-MM-dd HH:mm")))
              .arg(static_cast<double>(rows.size()) / 10.0)
              .arg(predictions
                       ? QString{}
                       : QStringLiteral(R"(,"s":"0","f":"0,0,0,0","q":"p")")));
    }
    if (rows.isEmpty()) {
      return json(bytes_of("io/coops/error_no_data.json"));
    }
    const QString body =
        predictions
            ? QStringLiteral(R"({"predictions":[%1]})")
            : QStringLiteral(R"({"metadata":{"id":"8729840"},"data":[%1]})");
    return json(body.arg(rows.join(QLatin1Char(','))).toUtf8());
  };
  Rig rig{script};
  rig.set_zone("UTC");
  rig.select(pensacola());
  REQUIRE(rig.settle());
  const qint64 now = test_now().time_since_epoch().count();
  constexpr qint64 hour = 3'600'000;
  const auto fetch = [&](qint64 begin, qint64 end) {
    REQUIRE(rig.query.setCustomRange(begin, end) ==
            mov::app::Query::RangeOutcome::Accepted);
    rig.time.advance(0ms);
    REQUIRE(rig.settle());
    REQUIRE(rig.details.kind() == Details::Kind::Ready);
  };

  SECTION("straddling now") {
    fetch(now - 2 * hour, now + 10 * hour);
    REQUIRE(rig.details.series()->rowCount({}) == 3);
    // Hourly, the end not included: three observed up to now, twelve
    // predicted, the residual only where both are.
    CHECK(rig.stat_values() == QStringList{QStringLiteral("0.20 m"),
                                           QStringLiteral("1.10 m"),
                                           QStringLiteral("0.00 m")});
    const auto& series = rig.details.series()->series();
    CHECK(series[0].series.size() == 3);
    CHECK(series[1].series.size() == 12);
    CHECK(series[2].series.size() == 3);
  }
  SECTION("wholly after now: predictions, and no error") {
    fetch(now + 24 * hour, now + 30 * hour);
    REQUIRE(rig.details.series()->rowCount({}) == 1);
    CHECK(rig.series_role(0, Role::LabelRole) == QStringLiteral("Predicted"));
    CHECK(rig.details.messageTitle().isEmpty());
    CHECK(rig.stat_values().first() == QStringLiteral("0.50 m"));
  }
}

TEST_CASE("NDBC and USGS data are displayed", "[app][details]") {
  Rig rig{answer};
  SECTION("a buoy: its shown column, with highest, lowest and mean") {
    rig.select(buoy());
    REQUIRE(rig.settle());
    REQUIRE(rig.details.kind() == Details::Kind::Ready);
    CHECK(rig.details.series()->rowCount({}) == 1);
    CHECK(rig.details.stats()->rowCount({}) == 3);
    CHECK(rig.details.sourceName() == QStringLiteral("NDBC"));
    // Not in the rig's catalogs: the id stands for the name.
    CHECK(rig.details.stationName() == QStringLiteral("41002"));
    CHECK(rig.details.position().isEmpty());
  }
  SECTION("a river: the series adopted") {
    rig.select(river());
    REQUIRE(rig.settle());
    REQUIRE(rig.details.kind() == Details::Kind::Ready);
    CHECK(rig.details.series()->rowCount({}) == 1);
    CHECK_FALSE(rig.series_role(0, Role::UnitRole).isEmpty());
    CHECK_FALSE(rig.details.seriesTitle().isEmpty());
  }
}

TEST_CASE("units and zone are displayed again without a refetch",
          "[app][details]") {
  Rig rig{answer};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  const std::size_t sent = rig.sent();
  const auto raw = std::get<Ready>(rig.details.state()).raw;
  // The residual shown: a visibility kept across the units change.
  rig.details.series()->setVisible(2, true);

  rig.display.chooseUnits(1);  // English
  REQUIRE(mov::test::drive_until(
      [&] {
        return rig.series_role(0, Role::UnitRole) == QStringLiteral("ft");
      },
      10s));
  CHECK(rig.details.kind() == Details::Kind::Ready);
  CHECK(rig.stat_values().front() == QStringLiteral("0.98 ft"));
  CHECK(rig.details.unitLine() == QStringLiteral("ft above MLLW"));
  CHECK(std::get<Ready>(rig.details.state()).raw == raw);
  const mov::app::SeriesListModel& series = *rig.details.series();
  CHECK(series.data(series.index(2), Role::VisibleRole).toBool());

  const auto when = [&rig] {
    const mov::app::StatListModel& stats = *rig.details.stats();
    return stats.data(stats.index(0), mov::app::StatListModel::WhenRole)
        .toString();
  };
  rig.set_zone("UTC");
  REQUIRE(mov::test::drive_until(
      [&] {
        return std::get<Ready>(rig.details.state()).inputs == rig.inputs();
      },
      10s));
  const QString in_utc = when();
  rig.set_zone("America/Chicago");  // five hours behind in October
  REQUIRE(mov::test::drive_until([&] { return when() != in_utc; }, 10s));
  CHECK(rig.sent() == sent);
}

TEST_CASE("units changed while the series are displayed: shown in them",
          "[app][details]") {
  Rig rig{answer};
  // Right after the outcome: the display under way, unless the pool
  // finished it before its continuation was attached (then it ran at once).
  QObject::connect(
      &rig.fetch, &mov::app::SelectionFetch::outcome,
      [&rig](mov::app::FetchGeneration, const mov::app::FetchOutcome& outcome) {
        if (std::holds_alternative<mov::app::Fetched>(outcome)) {
          rig.display.chooseUnits(1);
        }
      });
  rig.select(pensacola());
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK(rig.series_role(0, Role::UnitRole) == QStringLiteral("ft"));
  CHECK(std::get<Ready>(rig.details.state()).inputs == rig.inputs());
}

TEST_CASE("an NDBC column is displayed without a refetch", "[app][details]") {
  const auto quantity = [](Rig& rig) {
    return rig.series_role(0, Role::QuantityRole);
  };
  const auto choose_pressure = [](Rig& rig) {
    rig.query.chooseProduct(
        static_cast<int>(mov::view::NdbcColumn::air_pressure));
  };
  SECTION("at Ready") {
    Rig rig{answer};
    rig.select(buoy());
    REQUIRE(rig.settle());
    REQUIRE(rig.details.kind() == Details::Kind::Ready);
    CHECK(quantity(rig) == QStringLiteral("wind_speed"));
    const std::size_t sent = rig.sent();
    choose_pressure(rig);
    REQUIRE(mov::test::drive_until(
        [&] { return quantity(rig) == QStringLiteral("air_pressure"); }, 10s));
    CHECK(rig.sent() == sent);
    CHECK(std::get<Ready>(rig.details.state()).inputs.column ==
          view::NdbcColumn::air_pressure);
  }
  SECTION("while the fetch's series are displayed") {
    Rig rig{answer};
    QObject::connect(
        &rig.fetch, &mov::app::SelectionFetch::outcome,
        [&rig, &choose_pressure](mov::app::FetchGeneration,
                                 const mov::app::FetchOutcome& outcome) {
          if (std::holds_alternative<mov::app::Fetched>(outcome)) {
            choose_pressure(rig);
          }
        });
    rig.select(buoy());
    REQUIRE(rig.settle());
    REQUIRE(rig.details.kind() == Details::Kind::Ready);
    CHECK(quantity(rig) == QStringLiteral("air_pressure"));
  }
  SECTION("on Cancel: the same fetch, its data in the column") {
    bool hang = false;
    Rig rig{[&hang](const HttpRequest& r) {
      return hang ? FakeResponse{.when = Hang{}} : answer(r);
    }};
    rig.select(buoy());
    REQUIRE(rig.settle());
    hang = true;
    rig.details.retry();
    choose_pressure(rig);
    rig.details.cancel();
    REQUIRE(rig.details.kind() == Details::Kind::Ready);
    REQUIRE(mov::test::drive_until(
        [&] { return quantity(rig) == QStringLiteral("air_pressure"); }, 10s));
  }
}

TEST_CASE("each outcome's state and its words", "[app][details]") {
  SECTION("nothing selected, or a station of a layer gone: Empty") {
    Rig rig{answer};
    rig.select(
        view::ProjectStationRef{.layer = view::LayerId{1}, .station = 0});
    CHECK(rig.details.kind() == Details::Kind::Empty);
    CHECK(rig.details.sourceName().isEmpty());
    CHECK_FALSE(rig.details.messageTitle().isEmpty());
    rig.selection.clear();
    rig.time.advance(0ms);
    CHECK(rig.details.kind() == Details::Kind::Empty);
  }
  SECTION("a CO-OPS station without a catalog: Unlisted") {
    Rig rig{answer, false};
    rig.select(pensacola());
    CHECK(rig.details.kind() == Details::Kind::Unlisted);
    CHECK(rig.details.messageTitle() ==
          QStringLiteral("The NOAA CO-OPS station list is still loading."));
    CHECK_FALSE(rig.details.canRetry());
    // No catalog: the id names the station.
    CHECK(rig.details.stationName() == QStringLiteral("8729840"));
    CHECK(rig.details.stationType().isEmpty());
  }
  SECTION("a site without continuous series: NotOffered") {
    Rig rig{[](const HttpRequest& r) { return usgs_answer(r, false); }};
    rig.select(river());
    REQUIRE(rig.settle());
    CHECK(rig.details.kind() == Details::Kind::NotOffered);
    CHECK_FALSE(rig.details.messageTitle().isEmpty());
    CHECK_FALSE(rig.details.canRetry());
  }
  SECTION("a refused request: Failed, then Retry") {
    bool refuse = true;
    Rig rig{[&refuse](const HttpRequest& r) {
      return refuse ? json(bytes_of("io/coops/error_datum_not_at_station.json"),
                           400)
                    : answer(r);
    }};
    rig.select(pensacola());
    REQUIRE(rig.settle());
    CHECK(rig.details.kind() == Details::Kind::Failed);
    CHECK(rig.details.canRetry());
    // Plain words first; the account behind the disclosure.
    CHECK(rig.details.messageTitle() ==
          QStringLiteral("NOAA CO-OPS couldn't provide this data."));
    CHECK_FALSE(rig.details.messageDetails().isEmpty());
    CHECK(rig.details.series()->rowCount({}) == 0);
    refuse = false;
    rig.details.retry();
    CHECK(rig.details.kind() == Details::Kind::Loading);
    REQUIRE(rig.settle());
    CHECK(rig.details.kind() == Details::Kind::Ready);
  }
  SECTION("no progress for the stall timeout: Stalled") {
    Rig rig{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; }};
    rig.select(buoy());
    REQUIRE(mov::test::drive_until(
        [&] { return rig.fake.transport->hanging() > 0; }, 10s));
    CHECK(rig.details.kind() == Details::Kind::Loading);
    CHECK(rig.details.progressText() == QStringLiteral("Starting"));
    rig.time.advance(mov::app::SelectionFetch::stall_timeout);
    CHECK(rig.details.kind() == Details::Kind::Stalled);
    CHECK(rig.details.messageTitle() ==
          QStringLiteral("NDBC stopped sending data."));
    CHECK(rig.details.canRetry());
  }
  SECTION("Cancel without data shown before: Cancelled") {
    Rig rig{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; }};
    rig.select(buoy());
    rig.details.cancel();
    CHECK(rig.details.kind() == Details::Kind::Cancelled);
    CHECK(rig.details.messageTitle() == QStringLiteral("Download stopped."));
    CHECK(rig.details.canRetry());
  }
}

TEST_CASE("Cancel shows the last data again when they are the query's",
          "[app][details]") {
  bool hang = false;
  Rig rig{[&hang](const HttpRequest& r) {
    return hang ? FakeResponse{.when = Hang{}} : answer(r);
  }};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  const auto shown = std::get<Ready>(rig.details.state()).shown;
  hang = true;

  SECTION("the same station and query: the data again, as they were") {
    rig.details.series()->setVisible(2, true);  // the residual
    rig.details.retry();
    CHECK(rig.details.kind() == Details::Kind::Loading);
    rig.details.cancel();
    REQUIRE(rig.details.kind() == Details::Kind::Ready);
    CHECK(std::get<Ready>(rig.details.state()).shown == shown);
    const mov::app::SeriesListModel& series = *rig.details.series();
    CHECK(series.rowCount({}) == 3);
    CHECK(series.data(series.index(2), Role::VisibleRole).toBool());
  }
  SECTION("in other units since: the data again, displayed anew") {
    rig.details.retry();
    rig.display.chooseUnits(1);
    rig.details.cancel();
    CHECK(rig.details.kind() == Details::Kind::Ready);
    REQUIRE(mov::test::drive_until(
        [&] {
          return rig.series_role(0, Role::UnitRole) == QStringLiteral("ft");
        },
        10s));
  }
  SECTION("another range: Cancelled") {
    rig.query.chooseRange(1);  // 3 d
    rig.time.advance(0ms);
    CHECK(rig.details.kind() == Details::Kind::Loading);
    rig.details.cancel();
    CHECK(rig.details.kind() == Details::Kind::Cancelled);
  }
}

TEST_CASE("a new selection never shows the previous station's data",
          "[app][details]") {
  Rig rig{answer};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  int header = 0;
  QObject::connect(&rig.details, &Details::headerChanged, [&] { ++header; });
  rig.selection.select(buoy());
  CHECK(header == 1);
  CHECK(rig.details.kind() == Details::Kind::Loading);
  CHECK(rig.details.series()->rowCount({}) == 0);
  CHECK(rig.details.stats()->rowCount({}) == 0);
  rig.time.advance(0ms);
  REQUIRE(rig.settle());
  CHECK(std::get<Ready>(rig.details.state()).station == buoy());
}

TEST_CASE("a selection change while the series are displayed drops them",
          "[app][details]") {
  // To another station, or to none.
  const bool clear = GENERATE(false, true);
  CAPTURE(clear);
  Rig rig{answer};
  bool reselect = true;
  // Between the outcome and the display's install, before the zero-delay
  // restart: Pensacola's series must not show under the new header.
  QObject::connect(
      &rig.fetch, &mov::app::SelectionFetch::outcome,
      [&](mov::app::FetchGeneration, const mov::app::FetchOutcome& outcome) {
        if (reselect and std::holds_alternative<mov::app::Fetched>(outcome)) {
          reselect = false;
          if (clear) {
            rig.selection.clear();
          } else {
            rig.selection.select(buoy());
          }
        }
      });
  // Never a Ready of another station than the selected one.
  bool mismatch = false;
  QObject::connect(&rig.details, &Details::stateChanged, [&] {
    const auto* ready = std::get_if<Ready>(&rig.details.state());
    mismatch = mismatch or
               (ready != nullptr and rig.selection.current() != ready->station);
  });
  rig.select(pensacola());
  // The pool's display finishes in this time; ManualTime does not move,
  // so the restart waits.
  CHECK_FALSE(mov::test::drive_until([&] { return mismatch; }, 1s));
  CHECK_FALSE(reselect);
  CHECK(rig.details.kind() == Details::Kind::Loading);
  CHECK(rig.details.series()->rowCount({}) == 0);
  rig.time.advance(0ms);
  REQUIRE(rig.settle());
  if (clear) {
    CHECK(rig.details.kind() == Details::Kind::Empty);
  } else {
    CHECK(std::get<Ready>(rig.details.state()).station == buoy());
  }
}

TEST_CASE("progress over a USGS fetch's two steps", "[app][details]") {
  Rig rig{answer};
  rig.select(river());
  double last = 0.0;
  bool saw_two_steps = false;
  QObject::connect(&rig.details, &Details::stateChanged, [&] {
    if (rig.details.progressKnown()) {
      last = rig.details.progressFraction();
      saw_two_steps = saw_two_steps or rig.details.progressText().startsWith(
                                           QStringLiteral("Step 2 of 2"));
    }
  });
  REQUIRE(rig.settle());
  CHECK(saw_two_steps);
  CHECK(last == 1.0);
  CHECK(rig.details.progressText().isEmpty());
}

TEST_CASE("the series' rows: visibility by row", "[app][details]") {
  Rig rig{answer};
  rig.select(pensacola());
  REQUIRE(rig.settle());
  mov::app::SeriesListModel& series = *rig.details.series();
  int changed = 0;
  QObject::connect(&series, &mov::app::SeriesListModel::dataChanged,
                   [&] { ++changed; });
  series.setVisible(0, false);
  CHECK_FALSE(series.data(series.index(0), Role::VisibleRole).toBool());
  series.setVisible(0, false);  // unchanged: no signal
  series.setVisible(-1, true);  // no such row
  series.setVisible(3, true);
  CHECK(changed == 1);
  CHECK_FALSE(series.data(series.index(9), Role::LabelRole).isValid());
  CHECK_FALSE(series.data(series.index(0), Qt::DisplayRole).isValid());
  CHECK(series.roleNames().size() == 6);
  CHECK(rig.details.stats()->roleNames().size() == 4);
  const mov::app::StatListModel& stats = *rig.details.stats();
  CHECK(stats.data(stats.index(0), mov::app::StatListModel::LabelRole) ==
        QStringLiteral("Peak observed"));
  CHECK(stats.data(stats.index(0), mov::app::StatListModel::SwatchRole) ==
        0);  // observed
  CHECK_FALSE(stats.data(stats.index(0), Qt::DisplayRole).isValid());
  CHECK_FALSE(
      stats.data(stats.index(7), mov::app::StatListModel::LabelRole).isValid());
}

TEST_CASE("a project station's data, from its layer in memory",
          "[app][details]") {
  Rig rig{answer};
  QObject::connect(&rig.projects, &mov::app::ProjectLayerListModel::removed,
                   &rig.selection, &mov::app::Selection::forget_layer);
  const view::LayerId id = mov::test::app::add_project(
      rig.projects, "io/imeds/msl_small.imeds", QStringLiteral("gauges.imeds"));
  rig.selection.select(view::ProjectStationRef{.layer = id, .station = 1});
  CHECK(rig.details.kind() == Details::Kind::Loading);
  CHECK(rig.details.loadingTitle() == QStringLiteral("Reading gauges.imeds"));
  rig.time.advance(0ms);
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK(rig.sent() == 0);  // nothing fetched
  CHECK(rig.details.sourceName() == QStringLiteral("gauges.imeds"));
  CHECK(rig.details.sourceToken() == QStringLiteral("project"));
  CHECK(rig.details.sourceSlot() == 0);
  CHECK(rig.details.stationName() == QStringLiteral("NOAA_8413320"));
  CHECK(rig.details.stationType() == QStringLiteral("IMEDS"));
  // The footer names the file, not a fetch's age.
  CHECK(rig.details.fetchAge() == QStringLiteral("From gauges.imeds"));
  CHECK(rig.details.series()->rowCount({}) == 1);
  CHECK(rig.details.seriesTitle().toStdString() ==
        "Values");  // IMEDS names no quantity

  // The layer is removed: the selection lets go, the header follows.
  int headers = 0;
  QObject::connect(&rig.details, &Details::headerChanged, &rig.details,
                   [&] { ++headers; });
  rig.projects.remove(0);
  rig.time.advance(0ms);
  CHECK(headers >= 1);
  CHECK_FALSE(rig.selection.current().has_value());
  CHECK(rig.details.kind() == Details::Kind::Empty);
}

TEST_CASE("a project station's display is each column of its table",
          "[app][details]") {
  const view::LayerId id{1};
  auto built = mov::app::build_project_layer(
      id, QStringLiteral("gauges.imeds"), mov::io::FileType::imeds,
      mov::test::app::imeds_table("io/imeds/msl_small.imeds"));
  REQUIRE(built);
  const mov::app::Displayed shown = mov::app::derive_display(
      mov::app::ProjectSeries{.layer = *built, .station = 0},
      mov::app::DisplayInputs{.choice = view::DisplayChoice{},
                              .column = std::nullopt},
      QTimeZone::utc());
  REQUIRE(shown.derived.series.size() == 1);
  CHECK(shown.title.toStdString() == "Values");  // IMEDS names no quantity
  CHECK_FALSE(shown.summary.isEmpty());
  CHECK_FALSE(shown.tile_texts.empty());
}
