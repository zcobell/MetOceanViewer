// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The query's view-model (mov/app/query.hpp; docs/gui-design.md §4.7): its
// menus (sectioned list models) and defaults per provider and station type
// as the selection changes, requestEdited for the range, product, datum
// and series, fetchAsked for "Fetch range", displayChanged for the NDBC
// column, adopt emitting none, the range's limits, its texts in the display
// zone, and the calendar's days.

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/menu_list_model.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/time.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/usgs_sites.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/display.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"
#include "run_pair_support.hpp"

namespace {

using mov::app::Query;
using mov::test::app::catalog_of;
using mov::test::app::catalog_text;
using mov::test::app::Coops;
using mov::test::app::layer_of;
using mov::test::app::Ndbc;
using mov::test::app::ref;
using mov::test::app::Usgs;
using mov::test::usgs::by;
using mov::test::usgs::site;
using mov::test::usgs::site_id;
using namespace std::chrono_literals;

QString qs(std::string_view s) {
  return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

/// Counts a Query's signals.
struct Signals {
  explicit Signals(const Query& query) {
    QObject::connect(&query, &Query::requestEdited, &context,
                     [this] { ++request; });
    QObject::connect(&query, &Query::displayChanged, &context,
                     [this] { ++display; });
    QObject::connect(&query, &Query::rangeChanged, &context,
                     [this] { ++range; });
    QObject::connect(&query, &Query::menusChanged, &context,
                     [this] { ++menus; });
    QObject::connect(&query, &Query::choiceChanged, &context,
                     [this] { ++choice; });
    QObject::connect(&query, &Query::fetchAsked, &context, [this] { ++fetch; });
    QObject::connect(&query, &Query::stationChanged, &context,
                     [this] { ++station; });
  }
  int request = 0;
  int display = 0;
  int range = 0;
  int menus = 0;
  int choice = 0;
  int fetch = 0;
  int station = 0;
  /// The connections end with the counters: a Query may outlive them.
  QObject context;
};

/// A gauge with predictions and tidal datums, a met station, an air-gap
/// station and a prediction-only station.
std::shared_ptr<const mov::io::CoopsCatalog> coops_stations() {
  return catalog_of<Coops>(catalog_text("noaa_coops", R"(
{"id": "8729840", "name": "Pensacola", "lon": -87.2112, "lat": 30.4044,
 "coops": {"observed": ["six_minute", "hourly"], "met": ["wind"],
           "predictions": "any_interval",
           "datums_offered": ["MHHW", "MSL", "MLLW", "NAVD88"],
           "datums": {"MHHW": 0.195, "MLLW": -0.188, "NAVD88": -0.09}}},
{"id": "8735180", "name": "Met", "lon": -88.075, "lat": 30.25,
 "coops": {"met": ["air_temperature", "air_pressure"],
           "predictions": "any_interval"}},
{"id": "8517986", "name": "Air gap", "lon": -74.044831, "lat": 40.606224,
 "coops": {"air_gap": true}},
{"id": "8729108", "name": "Panama City", "lon": -85.6669, "lat": 30.1523,
 "coops": {"predictions": "any_interval"}})"));
}

/// A gauge that offers every kind of water level, and wind.
std::shared_ptr<const mov::io::CoopsCatalog> all_products() {
  return catalog_of<Coops>(catalog_text("noaa_coops", R"(
{"id": "8729840", "name": "Pensacola", "lon": -87.2112, "lat": 30.4044,
 "coops": {"observed": ["six_minute", "hourly"], "met": ["wind"],
           "predictions": "any_interval",
           "datums_offered": ["MLLW"], "datums": {"MLLW": -0.188}}})"));
}

/// The zones the tests' platform knows; its system zone is America/Chicago.
std::vector<std::string> known_zones() {
  return {"UTC", "America/Chicago", "Etc/GMT+5"};
}

/// The settings with `display` as the units and zone setting.
mov::view::UserSettings settings_with(const mov::view::DisplayChoice& display) {
  mov::view::UserSettings settings;
  settings.preferences.display = display;
  return settings;
}

/// The parts a Query listens to, and the Query, with `choice` as the units and
/// zone setting.
struct Rig {
  explicit Rig(const mov::view::DisplayChoice& choice = {},
               mov::core::Time now = mov::test::app::mid_november())
      : time{now},
        settings{settings_with(choice)},
        display{settings, zones, time},
        query{selection,
              {.layers = layers, .pairs = pairs, .saved = saved},
              time,
              display} {}

  mov::test::ManualTime time;
  mov::test::FakeZones zones{known_zones()};
  mov::app::SettingsStore settings;
  mov::app::DisplaySetting display;
  mov::app::Selection selection;
  mov::app::StationLayers layers;
  mov::app::ProjectLayerListModel projects;
  mov::app::RunPairs pairs{projects, layers};
  mov::app::SavedAnswers saved;
  Query query;
};

/// The labels a menu shows.
QStringList names(const mov::app::MenuListModel& menu) {
  QStringList out;
  for (int i = 0; i < menu.rowCount({}); ++i) {
    out.push_back(menu.data(menu.index(i), mov::app::MenuListModel::LabelRole)
                      .toString());
  }
  return out;
}

/// The whole-menu row of the shown row labelled `name`.
int row_of(const mov::app::MenuListModel& menu, std::string_view name) {
  const auto shown = names(menu).indexOf(qs(name));
  REQUIRE(shown >= 0);
  return menu
      .data(menu.index(static_cast<int>(shown)),
            mov::app::MenuListModel::RowRole)
      .toInt();
}

mov::view::ZoneId zone(std::string_view id) {
  auto z = mov::view::ZoneId::make(id);
  REQUIRE(z.has_value());
  return *z;
}

qint64 end_ms(const Query& q) {
  const QVariant end = q.rangeEndMs();
  REQUIRE(end.isValid());
  return end.toLongLong();
}

/// How long the range is, in milliseconds.
qint64 span(const Query& q) {
  const QVariant start = q.rangeStartMs();
  REQUIRE(start.isValid());
  return end_ms(q) - start.toLongLong();
}

/// What a CO-OPS station starts at.
struct Start {
  std::string_view product;
  std::string_view datum;
  bool datum_applies;
};

}  // namespace

TEST_CASE("the CO-OPS menus and defaults follow the selected station type",
          "[app][query]") {
  Rig rig;
  rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
  Query& q = rig.query;
  const auto starts_at = [&](std::string_view id, const Start& start) {
    INFO(id);
    rig.selection.select(ref<Coops>(id));
    CHECK(q.productMenu()->chosenLabel() == qs(start.product));
    CHECK(q.datumMenu()->chosenLabel() == qs(start.datum));
    CHECK(q.datumApplies() == start.datum_applies);
    CHECK(q.datumNote().isEmpty() == start.datum_applies);
    CHECK_FALSE(q.seriesPending());
    CHECK(q.parameterNote().isEmpty());
  };
  starts_at("8729840",
            {.product = "Water level", .datum = "MSL", .datum_applies = true});
  starts_at(
      "8735180",
      {.product = "Air pressure", .datum = "MSL", .datum_applies = false});
  CHECK(q.datumNote() == "Air pressure takes no datum");
  starts_at("8517986",
            {.product = "Air gap", .datum = "MSL", .datum_applies = false});
  starts_at("8729108", {.product = "Predicted only, 6 min",
                        .datum = "MSL",
                        .datum_applies = true});

  rig.selection.select(ref<Coops>("8729840"));
  const mov::app::MenuListModel& datums = *q.datumMenu();
  CHECK(names(datums) == QStringList{"MHHW", "MSL", "MLLW", "NAVD88", "STND"});
  CHECK(datums.data(datums.index(2), mov::app::MenuListModel::DetailRole) ==
        "Mean lower low water");
  CHECK(datums.data(datums.index(2), mov::app::MenuListModel::GroupRole) ==
        "Tidal");
  CHECK(datums.data(datums.index(3), mov::app::MenuListModel::GroupRole) ==
        "Geodetic and station");
  CHECK(datums.data(datums.index(1), mov::app::MenuListModel::ChosenRole)
            .toBool());
  CHECK(datums.chosenIndex() == 1);
  const mov::app::MenuListModel& products = *q.productMenu();
  CHECK(products.data(products.index(0), mov::app::MenuListModel::GroupRole) ==
        "Water level");
  CHECK(names(products).last() == "Wind");
  CHECK(products.data(products.index(products.count() - 1),
                      mov::app::MenuListModel::GroupRole) == "Meteorological");
  CHECK_FALSE(q.earliestDay().isValid());  // CO-OPS keeps each record whole
  CHECK(q.historyNote().isEmpty());
}

TEST_CASE("USGS, NDBC and project stations have their own menus",
          "[app][query]") {
  Rig rig;
  Query& q = rig.query;
  SECTION("nothing selected: no menus") {
    CHECK(q.productMenu()->total() == 0);
    CHECK(q.datumMenu()->total() == 0);
    CHECK(q.productMenu()->chosenIndex() == -1);
    CHECK(q.datumMenu()->chosenIndex() == -1);
    CHECK(q.parameterNote().isEmpty());
  }
  SECTION("a USGS site: the series menu is loading") {
    rig.selection.select(ref<Usgs>("USGS-07374000"));
    CHECK(q.seriesPending());
    CHECK(q.productMenu()->total() == 0);
    CHECK(q.parameterNote() == "Loading the site's series…");
    CHECK(q.rangeNote().isEmpty());
  }
  SECTION("an NDBC station: the columns, none chosen; data since 1970") {
    rig.selection.select(ref<Ndbc>("42040"));
    CHECK_FALSE(q.seriesPending());
    CHECK(names(*q.productMenu()).first() == "Wind speed");
    CHECK(q.productMenu()->chosenIndex() == -1);  // the result's default column
    CHECK(q.productMenu()->chosenLabel().isEmpty());
    CHECK(q.datumMenu()->total() == 0);
    CHECK_FALSE(q.datumApplies());
    CHECK(q.datumNote().isEmpty());
    CHECK(q.earliestDay() == QVariant{0});  // 1970-01-01
    CHECK(q.historyNote() == "NDBC data begin in 1970");
  }
  SECTION("a project station: no menus, no range") {
    rig.selection.select(mov::view::ProjectStationRef{
        .layer = mov::view::LayerId{1}, .station = 0});
    CHECK(q.productMenu()->total() == 0);
    CHECK(
        std::holds_alternative<mov::view::ProjectStation>(q.request().station));
    CHECK(q.parameterNote() == "Every series of the file");
    CHECK(q.rangeNote() == "A file's series cover their own times");
    CHECK(q.historyNote().isEmpty());
  }
  SECTION("a CO-OPS station before its list: says why") {
    rig.selection.select(ref<Coops>("8729840"));
    CHECK(q.parameterNote() == "Waiting for the CO-OPS station list");
  }
}

TEST_CASE("a menu's filter", "[app][query]") {
  Rig rig;
  rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
  rig.selection.select(ref<Coops>("8729840"));
  mov::app::MenuListModel& products = *rig.query.productMenu();
  const int all = products.count();
  REQUIRE(all > 2);
  products.setFilter(QStringLiteral("  OBSERVED  hourly"));
  CHECK(names(products) == QStringList{"Observed only, hourly"});
  CHECK(products.chosenIndex() == -1);  // the chosen row is filtered out
  // A row picked through the filter is its whole-menu row.
  rig.query.chooseProduct(row_of(products, "Observed only, hourly"));
  CHECK(products.chosenLabel() == "Observed only, hourly");
  CHECK(products.chosenIndex() == 0);
  // The group is searched too.
  products.setFilter(QStringLiteral("meteorological"));
  CHECK(names(products) == QStringList{"Wind"});
  products.setFilter(QStringLiteral("xyz"));
  CHECK(products.count() == 0);
  products.setFilter({});
  CHECK(products.count() == all);
  // A new station's menu starts unfiltered.
  products.setFilter(QStringLiteral("wind"));
  rig.selection.select(ref<Coops>("8735180"));
  CHECK(products.filter().isEmpty());
}

TEST_CASE("a USGS series with no recent data is hidden until asked",
          "[app][query]") {
  Rig rig;
  Query& q = rig.query;
  rig.selection.select(ref<Usgs>("USGS-07374000"));
  const auto today =
      std::chrono::floor<std::chrono::days>(mov::test::app::mid_november());
  q.adopt(site_id("USGS-07374000"),
          site({{.id = 'a', .code = "00060"},
                {.id = 'b',
                 .code = "00010",
                 .last = today - std::chrono::days{60}}}));
  mov::app::MenuListModel& products = *q.productMenu();
  CHECK(products.total() == 2);
  CHECK(names(products) == QStringList{"name of 00060"});
  CHECK(products.hiddenCount() == 1);
  products.setShowDormant(true);
  CHECK(names(products) == QStringList{"name of 00060", "name of 00010"});
  CHECK(products.data(products.index(1), mov::app::MenuListModel::GroupRole) ==
        "No data in 30 days");
  CHECK(products.data(products.index(1), mov::app::MenuListModel::DormantRole)
            .toBool());
  CHECK(products.hiddenCount() == 0);
  products.setShowDormant(false);
  // Typing finds it too.
  products.setFilter(QStringLiteral("00010"));
  CHECK(names(products) == QStringList{"name of 00010"});
  CHECK(products.hiddenCount() == 0);
}

TEST_CASE("a selection changes the menus, not the request", "[app][query]") {
  Rig rig;
  rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
  const Signals s{rig.query};
  rig.selection.select(ref<Coops>("8729840"));
  rig.selection.select(ref<Usgs>("USGS-07374000"));
  rig.selection.clear();
  CHECK(s.menus == 3);
  CHECK(s.choice == 3);
  CHECK(s.station == 3);
  // SelectionFetch hears Selection::changed itself.
  CHECK(s.request == 0);
  CHECK(s.display == 0);
}

TEST_CASE("the range menu", "[app][query]") {
  Rig rig{{.zone = zone("UTC")}};
  Query& q = rig.query;
  CHECK(Query::rangeNames() == QStringList{"Last 24 hours", "Last 3 days",
                                           "Last 5 days", "Last 30 days",
                                           "Custom range"});
  CHECK(q.rangeIndex() == 1);
  const qint64 november = std::chrono::duration_cast<std::chrono::milliseconds>(
                              mov::test::app::mid_november().time_since_epoch())
                              .count();
  CHECK(end_ms(q) == november);
  CHECK(span(q) == 3 * 86'400'000);
  CHECK(q.rangeText() == "Last 3 days");
  CHECK(q.rangeDescription() == "Last 3 days, up to now");
  CHECK(q.presetSpans() ==
        QStringList{"Nov 14, 00:00 – now", "Nov 12, 00:00 – now",
                    "Nov 10, 00:00 – now", "Oct 16, 00:00 – now"});

  SECTION("a preset is a request edit") {
    const Signals s{q};
    q.chooseRange(0);
    CHECK(q.rangeIndex() == 0);
    CHECK(s.request == 1);
    CHECK(s.range == 1);
    q.chooseRange(3);
    CHECK(span(q) == 30 * 86'400'000LL);
  }
  SECTION("the preset chosen already: nothing") {
    const Signals s{q};
    q.chooseRange(1);
    CHECK(s.request == 0);
    CHECK(s.range == 0);
  }
  SECTION("the Custom range from the date fields") {
    const Signals s{q};
    CHECK(q.setCustomRange(1'000, 61'000) == Query::RangeOutcome::Accepted);
    CHECK(q.rangeStartMs() == 1'000);
    CHECK(q.rangeEndMs() == 61'000);
    CHECK(s.request == 1);
    CHECK(s.fetch == 1);
    CHECK(q.rangeIndex() == 4);
    CHECK(q.setCustomRange(1'000, 61'000) == Query::RangeOutcome::Accepted);
    CHECK(s.request == 1);  // the same range: no edit, but asked for again
    CHECK(s.fetch == 2);
    CHECK(q.setCustomRange(61'000, 1'000) ==
          Query::RangeOutcome::EmptyOrInverted);
    CHECK(q.setCustomRange(0, mov::core::max_abs_time_ms + 1) ==
          Query::RangeOutcome::OutOfBounds);
    CHECK(s.request == 1);
    CHECK(s.fetch == 2);
    // It stays put as the clock moves.
    rig.time.advance(1h);
    CHECK(q.rangeStartMs() == 1'000);
  }
  SECTION("a Custom range of another year shows its years") {
    // Hurricane Katrina, then a range over New Year.
    const auto ms = [&q](const char* text) {
      const QVariant t = q.parseInstant(QString::fromLatin1(text));
      REQUIRE(t.isValid());
      return t.toLongLong();
    };
    REQUIRE(q.setCustomRange(ms("2005-08-25"), ms("2005-09-01")) ==
            Query::RangeOutcome::Accepted);
    CHECK(q.rangeText() == "Aug 25 – 31, 2005");
    CHECK(q.rangeDescription() ==
          "Custom range, Aug 25, 2005 00:00 to Sep 1, 2005 00:00 UTC");
    // Across a month: both months. Across a year: both years.
    REQUIRE(q.setCustomRange(ms("2005-08-25"), ms("2005-09-04")) ==
            Query::RangeOutcome::Accepted);
    CHECK(q.rangeText() == "Aug 25 – Sep 3, 2005");
    REQUIRE(q.setCustomRange(ms("2004-12-28"), ms("2005-01-04")) ==
            Query::RangeOutcome::Accepted);
    CHECK(q.rangeText() == "Dec 28, 2004 – Jan 3, 2005");
    // The same month of two years is not one month.
    REQUIRE(q.setCustomRange(ms("2004-08-25"), ms("2005-08-29")) ==
            Query::RangeOutcome::Accepted);
    CHECK(q.rangeText() == "Aug 25, 2004 – Aug 28, 2005");
    REQUIRE(q.setCustomRange(ms("2024-12-19"), ms("2026-11-12")) ==
            Query::RangeOutcome::Accepted);
    CHECK(q.rangeText() == "Dec 19, 2024 – Nov 11, 2026");
    REQUIRE(q.setCustomRange(ms("2005-08-25 10:00"), ms("2005-08-25 11:00")) ==
            Query::RangeOutcome::Accepted);
    CHECK(q.rangeText() == "Aug 25, 2005");
    // This year's: no year on the field, but always in the description.
    REQUIRE(q.setCustomRange(ms("2026-11-10"), ms("2026-11-12")) ==
            Query::RangeOutcome::Accepted);
    CHECK(q.rangeText() == "Nov 10 – 11");
    CHECK(q.rangeDescription() ==
          "Custom range, Nov 10, 2026 00:00 to Nov 12, 2026 00:00 UTC");
    // A minute into a day is that day; midnight is the day before.
    REQUIRE(q.setCustomRange(ms("2026-11-10"), ms("2026-11-12 00:01")) ==
            Query::RangeOutcome::Accepted);
    CHECK(q.rangeText() == "Nov 10 – 12");
    REQUIRE(q.setCustomRange(ms("2026-11-10"), ms("2026-11-11")) ==
            Query::RangeOutcome::Accepted);
    CHECK(q.rangeText() == "Nov 10");
    REQUIRE(q.setCustomRange(ms("2026-10-28"), ms("2026-11-03")) ==
            Query::RangeOutcome::Accepted);
    CHECK(q.rangeText() == "Oct 28 – Nov 2");
  }
  SECTION("a row that is no row: nothing") {
    const Signals s{q};
    q.chooseRange(-1);
    q.chooseRange(4);  // Custom: only setCustomRange makes one
    q.chooseRange(5);
    CHECK(s.request == 0);
    CHECK(s.range == 0);
  }
}

TEST_CASE("the date fields and the calendar's days, in the display zone",
          "[app][query]") {
  // 2026-11-15 00:00 UTC is 2026-11-14 18:00 in Chicago.
  const Rig rig{{.zone = zone("America/Chicago")}};
  const Query& q = rig.query;
  const QVariant evening = q.parseInstant(QStringLiteral("Nov 14, 2026 18:00"));
  REQUIRE(evening.isValid());
  CHECK(evening == q.rangeEndMs());
  CHECK(q.parseInstant(QStringLiteral("2026-11-14 18:00")) == evening);
  CHECK_FALSE(q.parseInstant(QStringLiteral("tomorrow")).isValid());
  CHECK(q.formatInstant(end_ms(q)) == "Nov 14, 2026 18:00");

  // Day numbers count from 1970-01-01 on the zone's calendar.
  const int day = q.today();
  CHECK(day == q.dayOfInstant(end_ms(q)));
  const auto utc_day =
      std::chrono::floor<std::chrono::days>(mov::test::app::mid_november())
          .time_since_epoch()
          .count();
  CHECK(day == utc_day - 1);
  // The same time of day, three days earlier.
  CHECK(q.instantOnDay(day - 3, end_ms(q)) == end_ms(q) - 3 * 86'400'000LL);
  // The whole of a day.
  CHECK(q.formatInstant(q.startOfDay(day)) == "Nov 14, 2026 00:00");
  CHECK(q.formatInstant(q.endOfDay(day)) == "Nov 14, 2026 23:59");
}

TEST_CASE("a range goes past today only with predictions", "[app][query]") {
  // Decision 121. 2026-11-15 00:00 UTC, in UTC.
  Rig rig{{.zone = zone("UTC")}};
  Query& q = rig.query;
  rig.layers.install<Coops>(layer_of<Coops>(all_products()));
  rig.selection.select(ref<Coops>("8729840"));
  constexpr qint64 day = 86'400'000;
  const qint64 now = end_ms(q);

  for (const char* const label :
       {"Water level", "Water level, hourly", "Predicted only, 6 min",
        "Predicted only, hourly"}) {
    INFO(label);
    q.chooseProduct(row_of(*q.productMenu(), label));
    // Two years on: 2028-11-15, 731 days with the leap day.
    CHECK(q.latestDay() == q.today() + 731);
    CHECK(q.futureNote() == "Predictions reach 2 years ahead");
    CHECK(q.boundProblem(now + 731 * day).isEmpty());
    CHECK(q.boundProblem(now + 732 * day) == "Predictions reach 2 years ahead");
    CHECK(q.setCustomRange(now, now + 732 * day) ==
          Query::RangeOutcome::AfterPredictions);
    // Before now, straddling it, and wholly after it.
    CHECK(q.setCustomRange(now - 2 * day, now - day) ==
          Query::RangeOutcome::Accepted);
    CHECK(q.setCustomRange(now - day, now + 9 * day) ==
          Query::RangeOutcome::Accepted);
    CHECK(q.setCustomRange(now + 8 * day, now + 9 * day) ==
          Query::RangeOutcome::Accepted);
    CHECK(q.rangeLimitNote().isEmpty());
  }
  for (const char* const label :
       {"Observed only, 6 min", "Observed only, hourly", "Wind"}) {
    INFO(label);
    q.chooseProduct(row_of(*q.productMenu(), "Water level"));
    REQUIRE(q.setCustomRange(now - day, now + 9 * day) ==
            Query::RangeOutcome::Accepted);
    // The range carried over is kept, with the reason.
    const Signals s{q};
    int noted = 0;
    const QObject context;  // after it `noted` is gone, and q signals on
    QObject::connect(&q, &Query::rangeNotesChanged, &context,
                     [&noted] { ++noted; });
    q.chooseProduct(row_of(*q.productMenu(), label));
    CHECK(noted > 0);
    CHECK(s.range == 0);
    CHECK(end_ms(q) == now + 9 * day);
    CHECK(q.rangeLimitNote() == "No data after today");
    CHECK(q.latestDay() == q.today());
    CHECK(q.futureNote() == "After today");
    CHECK(q.boundProblem(now + day) == "After today");
    CHECK(q.setCustomRange(now - day, now + day) ==
          Query::RangeOutcome::AfterToday);
    CHECK(q.setCustomRange(now - 2 * day, now - day) ==
          Query::RangeOutcome::Accepted);
    CHECK(q.rangeLimitNote().isEmpty());
  }
  // Tomorrow is today a day later.
  rig.time.advance(24h);
  CHECK(q.setCustomRange(now - day, now + day) ==
        Query::RangeOutcome::Accepted);
}

TEST_CASE("the times the clocks repeat and skip", "[app][query]") {
  const Rig rig{{.zone = zone("America/Chicago")}};
  const Query& q = rig.query;
  const auto utc_ms = [](std::chrono::year_month_day day,
                         std::chrono::minutes time) {
    return static_cast<qint64>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            (std::chrono::sys_days{day} + time).time_since_epoch())
            .count());
  };
  SECTION("autumn: a typed 01:30 is the first; both read 01:30") {
    // 2026-11-01: 06:30Z is 01:30 CDT, 07:30Z is 01:30 CST.
    const auto night = std::chrono::November / 1 / 2026;
    CHECK(q.parseInstant(QStringLiteral("Nov 1, 2026 01:30")) ==
          QVariant{utc_ms(night, 6h + 30min)});
    CHECK(q.formatInstant(utc_ms(night, 6h + 30min)) == "Nov 1, 2026 01:30");
    CHECK(q.formatInstant(utc_ms(night, 7h + 30min)) == "Nov 1, 2026 01:30");
  }
  SECTION("spring: 02:30 is no time, and the field says so") {
    const auto skipped = QStringLiteral("Mar 8, 2026 02:30");
    CHECK_FALSE(q.parseInstant(skipped).isValid());
    CHECK(q.textProblem(skipped) == "The clocks skip that time");
    CHECK(q.parseInstant(QStringLiteral("Mar 8, 2026 03:00")) ==
          QVariant{utc_ms(std::chrono::March / 8 / 2026, 8h)});
  }
  SECTION("no date at all") {
    CHECK(q.textProblem(QStringLiteral("soon")) == "Not a date and time");
    CHECK(q.textProblem(QStringLiteral("Mar 8, 2026")).isEmpty());
  }
}

TEST_CASE("a range outside what the provider has is refused, or said",
          "[app][query]") {
  // 2026-11-15 00:00 UTC, in UTC. NDBC's data begin in 1970.
  Rig rig{{.zone = zone("UTC")}};
  Query& q = rig.query;
  constexpr qint64 day = 86'400'000;
  const qint64 today = q.today() * day;
  rig.selection.select(ref<Ndbc>("42040"));

  SECTION("a start before the first day") {
    CHECK(q.boundProblem(-1) == "NDBC data begin in 1970");
    CHECK(q.boundProblem(0).isEmpty());
    const Signals s{q};
    CHECK(q.setCustomRange(-1, day) == Query::RangeOutcome::BeforeHistory);
    CHECK(s.request == 0);
    CHECK(s.fetch == 0);
    CHECK(q.rangeIndex() == 1);
    CHECK(q.setCustomRange(0, day) == Query::RangeOutcome::Accepted);
    CHECK(q.rangeLimitNote().isEmpty());
  }
  SECTION("an end after today; today's last minute is no such") {
    CHECK(q.boundProblem(today + day) == "After today");
    CHECK(q.setCustomRange(0, today + day) == Query::RangeOutcome::AfterToday);
    CHECK(q.boundProblem(today + day - 60'000).isEmpty());
    CHECK(q.setCustomRange(0, today + day - 60'000) ==
          Query::RangeOutcome::Accepted);
  }
  SECTION("a range carried from a station with older data: the reason") {
    rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
    rig.selection.select(ref<Coops>("8729840"));
    REQUIRE(q.setCustomRange(-400 * day, day) == Query::RangeOutcome::Accepted);
    CHECK(q.rangeLimitNote().isEmpty());
    int notified = 0;
    QObject::connect(&q, &Query::rangeNotesChanged,
                     [&notified] { ++notified; });
    rig.selection.select(ref<Ndbc>("42040"));
    CHECK(q.rangeLimitNote() == "NDBC data begin in 1970");
    CHECK(notified > 0);
    q.chooseRange(0);
    CHECK(q.rangeLimitNote().isEmpty());
  }
  SECTION("no station: no limit but today") {
    rig.selection.clear();
    CHECK(q.boundProblem(-400 * day).isEmpty());
    CHECK(q.boundProblem(today + day) == "After today");
  }
}

TEST_CASE("a range that does not fit at the clock's now", "[app][query]") {
  const mov::core::Time far{
      std::chrono::milliseconds{mov::core::max_abs_time_ms}};
  const Rig rig{{}, far + 2min};
  const Query& q = rig.query;
  CHECK_FALSE(q.rangeStartMs().isValid());
  CHECK_FALSE(q.rangeEndMs().isValid());
  CHECK(q.rangeDescription() == "Last 3 days, up to now");
  CHECK(q.presetSpans().first().isEmpty());
  CHECK(q.rangeLimitNote().isEmpty());
}

TEST_CASE("the product and datum emit requestEdited", "[app][query]") {
  Rig rig;
  rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
  rig.selection.select(ref<Coops>("8729840"));
  Query& q = rig.query;

  SECTION("a product") {
    const Signals s{q};
    q.chooseProduct(row_of(*q.productMenu(), "Wind"));
    CHECK(s.request == 1);
    CHECK(s.choice == 1);
    CHECK_FALSE(q.datumApplies());
    CHECK(q.productMenu()->chosenLabel() == "Wind");
  }
  SECTION("a datum the product takes") {
    const Signals s{q};
    q.chooseDatum(row_of(*q.datumMenu(), "NAVD88"));
    CHECK(s.request == 1);
    CHECK(s.choice == 1);
    CHECK(q.datumMenu()->chosenLabel() == "NAVD88");
  }
  SECTION("a datum while the product takes none: the choice only") {
    q.chooseProduct(row_of(*q.productMenu(), "Wind"));
    const Signals s{q};
    q.chooseDatum(row_of(*q.datumMenu(), "NAVD88"));
    CHECK(s.request == 0);
    CHECK(s.choice == 1);
    CHECK(q.datumMenu()->chosenLabel() == "NAVD88");
  }
  SECTION("the default datum picked: the user's now, and no other request") {
    const Signals s{q};
    q.chooseDatum(q.datumMenu()->chosenIndex());
    CHECK(s.request == 0);
    CHECK(s.choice == 1);
    CHECK(q.picked_datum() == mov::view::chosen_datum(q.request().station));
  }
  SECTION("what is chosen, or no row: nothing") {
    q.chooseDatum(q.datumMenu()->chosenIndex());
    const Signals s{q};
    q.chooseDatum(q.datumMenu()->chosenIndex());
    q.chooseProduct(q.productMenu()->chosenIndex());
    q.chooseProduct(-1);
    q.chooseProduct(q.productMenu()->total());
    q.chooseDatum(99);
    CHECK(s.request == 0);
    CHECK(s.choice == 0);
    CHECK(s.display == 0);
  }
}

// Decision 153.
TEST_CASE("the datum picked last is where the next stations start",
          "[app][query]") {
  Rig rig;
  const auto catalog = catalog_of<Coops>(catalog_text("noaa_coops", R"(
{"id": "8729840", "name": "Pensacola", "lon": -87.2112, "lat": 30.4044,
 "coops": {"observed": ["six_minute"],
           "datums_offered": ["MSL", "MLLW", "NAVD88"],
           "datums": {"MLLW": -0.188, "NAVD88": -0.09}}},
{"id": "8735180", "name": "Dauphin Island", "lon": -88.075, "lat": 30.25,
 "coops": {"observed": ["six_minute"],
           "datums_offered": ["MSL", "MLLW", "NAVD88"],
           "datums": {"MLLW": -0.18, "NAVD88": -0.05}}},
{"id": "8729108", "name": "Panama City", "lon": -85.6669, "lat": 30.1523,
 "coops": {"observed": ["six_minute"],
           "datums_offered": ["MSL", "MLLW"],
           "datums": {"MLLW": -0.2}}})"));
  Query& q = rig.query;
  const auto datum_at = [&](std::string_view id) {
    rig.selection.select(ref<Coops>(id));
    return q.datumMenu()->chosenLabel();
  };

  SECTION("none picked: each at its default") {
    rig.layers.install<Coops>(layer_of<Coops>(catalog));
    CHECK(datum_at("8729840") == "MSL");
    CHECK(datum_at("8735180") == "MSL");
    CHECK_FALSE(q.picked_datum().has_value());
  }
  SECTION("kept past a station that does not serve it, and one of another") {
    rig.layers.install<Coops>(layer_of<Coops>(catalog));
    REQUIRE(datum_at("8729840") == "MSL");
    q.chooseDatum(row_of(*q.datumMenu(), "NAVD88"));
    CHECK(datum_at("8729108") == "MSL");
    rig.selection.select(ref<Ndbc>("42040"));
    CHECK(datum_at("8735180") == "NAVD88");
  }
  SECTION("the default picked where the kept one is not served replaces it") {
    rig.layers.install<Coops>(layer_of<Coops>(catalog));
    REQUIRE(datum_at("8729840") == "MSL");
    q.chooseDatum(row_of(*q.datumMenu(), "NAVD88"));
    REQUIRE(datum_at("8729108") == "MSL");
    const Signals s{q};
    q.chooseDatum(row_of(*q.datumMenu(), "MSL"));
    CHECK(s.request == 0);  // it was there already
    CHECK(datum_at("8735180") == "MSL");
  }
  SECTION("a row that is no row picks nothing") {
    rig.layers.install<Coops>(layer_of<Coops>(catalog));
    REQUIRE(datum_at("8729840") == "MSL");
    q.chooseDatum(99);
    CHECK_FALSE(q.picked_datum().has_value());
  }
  SECTION("a station listed only later starts there too") {
    rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
    REQUIRE(datum_at("8729840") == "MSL");
    q.chooseDatum(row_of(*q.datumMenu(), "NAVD88"));
    rig.layers.install<Coops>(
        layer_of<Coops>(catalog_of<Coops>(catalog_text("noaa_coops", R"(
{"id": "8517986", "name": "Air gap", "lon": -74.044831, "lat": 40.606224,
 "coops": {"air_gap": true}})"))));
    REQUIRE(datum_at("8735180").isEmpty());  // not in this list
    rig.layers.install<Coops>(layer_of<Coops>(catalog));
    CHECK(q.datumMenu()->chosenLabel() == "NAVD88");
  }
}

TEST_CASE("a gauge beside a run starts on the run's datum", "[app][query]") {
  Rig rig;
  mov::test::app::without_other_networks(rig.layers);
  Query& q = rig.query;
  const auto choice = [&q] {
    const auto* const coops =
        std::get_if<mov::view::CoopsChoice>(&q.request().station);
    REQUIRE(coops != nullptr);
    return *coops;
  };
  const auto add_the_run = [&rig] {
    static_cast<void>(mov::test::app::add_run(
        rig.projects, mov::test::app::run_of_five_days(),
        QStringLiteral("Run")));
  };
  const auto pensacola = ref<Coops>("8729840");

  SECTION("which is above NAVD88") {
    add_the_run();
    rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
    rig.selection.select(pensacola);
    CHECK(q.datumMenu()->chosenLabel() == "NAVD88");
    CHECK(choice().datum_by() == mov::view::DatumBy::follows_run);
    // Nobody picked it: the next station starts at its default.
    CHECK_FALSE(q.picked_datum().has_value());
  }
  SECTION("also where the catalog comes later") {
    add_the_run();
    rig.selection.select(pensacola);
    rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
    CHECK(q.datumMenu()->chosenLabel() == "NAVD88");
    CHECK(choice().datum_by() == mov::view::DatumBy::follows_run);
  }
  SECTION("but on the user's own, once they picked one") {
    add_the_run();
    rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
    rig.selection.select(pensacola);
    q.chooseDatum(row_of(*q.datumMenu(), "MLLW"));
    rig.selection.select(ref<Coops>("8729108"));
    rig.selection.select(pensacola);
    CHECK(q.datumMenu()->chosenLabel() == "MLLW");
    CHECK(choice().datum_by() == mov::view::DatumBy::user);
  }
  SECTION("and a run that comes later changes nothing") {
    rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
    rig.selection.select(pensacola);
    add_the_run();
    CHECK(q.datumMenu()->chosenLabel() == "MSL");
    CHECK(choice().datum_by() == mov::view::DatumBy::by_default);
  }
}

TEST_CASE("the selected station is shown on a datum asked for beside a run",
          "[app][query]") {
  Rig rig;
  Query& q = rig.query;
  rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
  rig.selection.select(ref<Coops>("8729840"));
  int picked = 0;
  QObject::connect(&q, &Query::datumPicked, &q, [&picked] { ++picked; });

  q.show_on(mov::core::coops::Datum::navd88);
  CHECK(q.datumMenu()->chosenLabel() == "NAVD88");
  CHECK(q.picked_datum() == mov::core::coops::Datum::navd88);
  CHECK(picked == 1);
  // The menu picks one as well.
  q.chooseDatum(row_of(*q.datumMenu(), "MLLW"));
  CHECK(picked == 2);
}

TEST_CASE("the selected station shows what a run beside it has",
          "[app][query]") {
  Rig rig;
  Query& q = rig.query;
  rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
  rig.selection.select(ref<Coops>("8729840"));
  const auto request = q.request().station;
  q.show_compared(mov::core::QuantityId{mov::core::Quantity::wind_speed});
  const auto* const coops =
      std::get_if<mov::view::CoopsChoice>(&q.request().station);
  REQUIRE(coops != nullptr);
  CHECK(std::holds_alternative<mov::core::coops::Meteorological>(
      coops->product().choice));
  // What it does not have changes nothing.
  const auto wind = q.request().station;
  q.show_compared(mov::core::QuantityId{mov::core::Quantity::wave_height});
  CHECK((q.request().station == wind));
  CHECK_FALSE((q.request().station == request));
}

TEST_CASE("a gauge waits for the run beside it while that has no pair yet",
          "[app][query]") {
  Rig rig;
  Query& q = rig.query;
  static_cast<void>(mov::test::app::add_run(
      rig.projects, mov::test::app::run_of_five_days(), QStringLiteral("Run")));
  // Another network's station can be nearer to the run.
  rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
  rig.selection.select(ref<Coops>("8729840"));
  CHECK(q.datumMenu()->chosenLabel() == "MSL");
  int edits = 0;
  QObject::connect(&q, &Query::requestEdited, &q, [&edits] { ++edits; });

  SECTION("and takes its datum then, once") {
    mov::test::app::without_other_networks(rig.layers);
    CHECK(q.datumMenu()->chosenLabel() == "NAVD88");
    CHECK(edits == 1);
    rig.projects.remove(0);
    CHECK(q.datumMenu()->chosenLabel() == "NAVD88");
    CHECK(edits == 1);
  }
  SECTION("but keeps the one that the user picked meanwhile") {
    q.chooseDatum(row_of(*q.datumMenu(), "MLLW"));
    edits = 0;
    mov::test::app::without_other_networks(rig.layers);
    CHECK(q.datumMenu()->chosenLabel() == "MLLW");
    CHECK(edits == 0);
  }
}

TEST_CASE("the NDBC column emits displayChanged", "[app][query]") {
  Rig rig;
  Query& q = rig.query;
  rig.selection.select(ref<Ndbc>("42040"));
  const Signals s{q};
  q.chooseProduct(row_of(*q.productMenu(), "Wave height"));
  CHECK(q.productMenu()->chosenIndex() == 3);
  CHECK(s.display == 1);
  CHECK(s.choice == 1);
  CHECK(s.request == 0);
}

TEST_CASE("another zone: the range's texts again, no request", "[app][query]") {
  Rig rig{{.zone = zone("UTC")}};
  Query& q = rig.query;
  const qint64 end = end_ms(q);
  REQUIRE(q.setCustomRange(end - 86'400'000, end) ==
          Query::RangeOutcome::Accepted);
  CHECK(q.rangeText() == "Nov 14");
  const Signals s{q};
  rig.display.chooseQuickZone(0);  // the system's
  CHECK(s.range == 1);
  CHECK(s.request == 0);
  CHECK(s.display == 0);  // Details hears DisplaySetting itself
  CHECK(q.rangeEndMs() == end);
  rig.display.chooseUnits(1);
  CHECK(s.range == 1);
}

TEST_CASE("the range of a file's station is the time that its data span",
          "[app][query]") {
  Rig rig{{.zone = zone("UTC")}};
  const Query& q = rig.query;
  const mov::core::Time first{
      std::chrono::sys_days{std::chrono::year{2008} / 9 / 10}};
  const auto storm = mov::core::TimeRange::make(first, first + 100h);
  const auto lately = mov::core::TimeRange::make(
      mov::test::app::mid_november() - 50h, mov::test::app::mid_november());
  REQUIRE(storm);
  REQUIRE(lately);
  const Signals s{q};
  // A gauge's is what was asked, whatever its chart spans.
  rig.selection.select(ref<Coops>("8729840"));
  rig.query.set_charted(*storm);
  CHECK(q.rangeText() == "Last 3 days");
  rig.query.set_charted(std::nullopt);
  CHECK(s.range == 0);

  rig.selection.select(mov::view::ProjectStationRef{
      .layer = mov::view::LayerId{1}, .station = 0});
  CHECK(s.range == 1);
  // Nothing on the chart yet.
  CHECK(q.rangeText() == "Times from file");
  CHECK(q.rangeDescription() == "Times from file");

  rig.query.set_charted(*storm);
  CHECK(s.range == 2);
  CHECK(q.rangeText() == "Sep 10 – 14, 2008");
  CHECK(q.rangeDescription() == "Sep 10, 2008 00:00 to Sep 14, 2008 04:00 UTC");
  rig.query.set_charted(*storm);
  CHECK(s.range == 2);
  // As a Custom range has it: this year's days without the year.
  rig.query.set_charted(*lately);
  CHECK_FALSE(q.rangeText().contains("20"));
  // It stays off, with the reason.
  CHECK(q.rangeNote() == "A file's series cover their own times");

  rig.selection.select(ref<Coops>("8729840"));
  CHECK(s.range == 4);
  CHECK(q.rangeText() == "Last 3 days");
}

TEST_CASE("a range past today says nothing of a file's data", "[app][query]") {
  Rig rig{{.zone = zone("UTC")}};
  rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
  rig.selection.select(ref<Coops>("8729840"));
  const qint64 now = end_ms(rig.query);
  REQUIRE(rig.query.setCustomRange(now, now + (3 * 86'400'000LL)) ==
          Query::RangeOutcome::Accepted);
  rig.selection.select(ref<Ndbc>("41002"));
  REQUIRE_FALSE(rig.query.rangeLimitNote().isEmpty());
  rig.selection.select(mov::view::ProjectStationRef{
      .layer = mov::view::LayerId{1}, .station = 0});
  CHECK(rig.query.rangeLimitNote().isEmpty());
}

TEST_CASE("adopt installs the USGS series and emits neither signal",
          "[app][query]") {
  Rig rig;
  Query& q = rig.query;
  rig.selection.select(ref<Usgs>("USGS-07374000"));
  const auto river =
      site({{.id = 'a', .code = "00060"}, {.id = 'b', .code = "00065"}});

  SECTION("the series of a site no longer selected: nothing at all") {
    const Signals s{q};
    q.adopt(site_id("USGS-01646500"), river);
    CHECK(q.seriesPending());
    CHECK(s.menus == 0);
  }
  SECTION("the selected site's: its menu, the default series chosen") {
    const Signals s{q};
    q.adopt(site_id("USGS-07374000"), river);
    CHECK_FALSE(q.seriesPending());
    CHECK(q.parameterNote().isEmpty());
    CHECK(names(*q.productMenu()) ==
          QStringList{"name of 00065", "name of 00060"});
    CHECK(q.productMenu()->chosenIndex() == 0);
    CHECK(q.productMenu()->chosenDetail() == "00065");
    CHECK(s.menus == 1);
    CHECK(s.choice == 1);
    // No edge back to SelectionFetch (§4.1 ★).
    CHECK(s.request == 0);
    CHECK(s.display == 0);
  }
  SECTION("the user's choice of series is a request edit") {
    q.adopt(site_id("USGS-07374000"), river);
    const Signals s{q};
    q.chooseProduct(1);
    CHECK(s.request == 1);
    const auto& usgs = std::get<mov::view::UsgsChoice>(q.request().station);
    const auto* const menu =
        std::get_if<mov::view::UsgsSeriesMenu>(&usgs.series);
    REQUIRE(menu != nullptr);
    CHECK(menu->chosen_series() == by("00060"));
  }
}

TEST_CASE("a CO-OPS catalog installed later lists the selected station",
          "[app][query]") {
  Rig rig;
  Query& q = rig.query;
  rig.selection.select(ref<Coops>("8729840"));
  CHECK(q.productMenu()->total() == 0);
  CHECK(q.request().station ==
        mov::view::StationChoice{mov::view::CoopsUnlisted{
            .station = mov::test::providers::station<Coops>("8729840"),
            .reason = mov::view::UnlistedReason::no_catalog,
            .wish = std::nullopt}});

  SECTION("another provider's catalog: nothing") {
    const Signals s{q};
    rig.layers.install<Ndbc>(
        layer_of<Ndbc>(mov::test::app::two_ndbc_stations()));
    CHECK(s.menus == 0);
  }
  SECTION("the CO-OPS catalog: menus, and a request to make") {
    const Signals s{q};
    rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
    CHECK(q.productMenu()->chosenLabel() == "Water level");
    CHECK(s.menus == 1);
    CHECK(s.request == 1);
    // The same catalog again: nothing changes.
    rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
    CHECK(s.menus == 1);
    CHECK(s.request == 1);
  }
}

// ---- A choice made elsewhere ----

TEST_CASE("the next selection starts with the choice given for it",
          "[app][query]") {
  Rig rig;
  rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
  const auto gauge = ref<Coops>("8729840");
  rig.selection.select(gauge);
  // Not a datum: a picked one is kept for the next stations.
  rig.query.chooseProduct(1);
  const auto made =
      mov::test::must(mov::view::as_member(rig.query.request().station));
  rig.selection.select(ref<Ndbc>("42001"));

  SECTION("of that station") {
    rig.query.start_with(made);
    rig.selection.select(gauge);
    CHECK(rig.query.request().station == mov::view::station_choice(made));
    // Once: the selection after it starts at the defaults again.
    rig.selection.clear();
    rig.selection.select(gauge);
    CHECK(rig.query.request().station != mov::view::station_choice(made));
  }
  SECTION("another station's selection forgets it") {
    rig.query.start_with(made);
    rig.selection.select(ref<Coops>("8729108"));
    rig.selection.select(gauge);
    CHECK(rig.query.request().station != mov::view::station_choice(made));
  }
  SECTION("for the station selected it is an edit") {
    rig.selection.select(gauge);
    const Signals signals{rig.query};
    rig.query.start_with(made);
    CHECK(rig.query.request().station == mov::view::station_choice(made));
    CHECK(signals.request == 1);
    CHECK(signals.station == 0);
    rig.query.start_with(made);
    CHECK(signals.request == 1);
  }
  SECTION("what is gone of it is said, though nothing else changes") {
    rig.selection.select(gauge);
    const auto now =
        mov::test::must(mov::view::as_member(rig.query.request().station));
    const auto was =
        std::get<mov::view::SavedCoops>(mov::view::saved_choice(now));
    // This station serves no such datum: it is shown on the one it has.
    mov::view::CoopsWish wish = mov::test::must(was.wish);
    wish.datum = mov::core::coops::Datum::igld85;
    REQUIRE(rig.query.goneNote().isEmpty());
    const Signals signals{rig.query};
    rig.query.start_with(mov::view::from_saved(
        mov::view::SavedCoops{.station = was.station, .wish = wish}));
    CHECK(rig.query.goneNote() == "This station no longer offers IGLD85");
    CHECK(signals.choice > 0);
  }
  SECTION("a buoy's other column fetches nothing") {
    const auto automatic =
        mov::test::must(mov::view::as_member(rig.query.request().station));
    rig.query.chooseProduct(1);
    const Signals signals{rig.query};
    rig.query.start_with(automatic);
    CHECK(signals.request == 0);
    CHECK(signals.display == 1);
    CHECK(rig.query.request().station == mov::view::station_choice(automatic));
  }
}
