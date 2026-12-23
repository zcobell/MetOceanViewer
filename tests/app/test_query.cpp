// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The query's view-model (mov/app/query.hpp; docs/gui-design.md §4.7): its
// menus (sectioned list models) and defaults per provider and station type
// as the selection changes, requestEdited for the range, product, datum
// and series, displayChanged for the units, zone and NDBC column, adopt
// emitting neither, the units and zone as the user's one setting, the
// range's texts in the display zone, and the calendar's days.

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "mov/app/menu_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/usgs_sites.hpp"
#include "mov/view/display.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"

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
    QObject::connect(&query, &Query::requestEdited, [this] { ++request; });
    QObject::connect(&query, &Query::displayChanged, [this] { ++display; });
    QObject::connect(&query, &Query::rangeChanged, [this] { ++range; });
    QObject::connect(&query, &Query::menusChanged, [this] { ++menus; });
    QObject::connect(&query, &Query::choiceChanged, [this] { ++choice; });
    QObject::connect(&query, &Query::unitsChanged, [this] { ++units; });
    QObject::connect(&query, &Query::zonesChanged, [this] { ++zones; });
  }
  int request = 0;
  int display = 0;
  int range = 0;
  int menus = 0;
  int choice = 0;
  int units = 0;
  int zones = 0;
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

/// The parts a Query listens to, and the Query, with `display` as the
/// units and zone setting.
struct Rig {
  explicit Rig(const mov::view::DisplayChoice& display = {},
               mov::core::Time now = mov::test::app::mid_november())
      : time{now},
        settings{settings_with(display)},
        query{selection, layers, time, zones, settings} {}

  mov::test::ManualTime time;
  mov::test::FakeZones zones{known_zones()};
  mov::app::SettingsStore settings;
  mov::app::Selection selection;
  mov::app::StationLayers layers;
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
            {.product = "Water level", .datum = "MLLW", .datum_applies = true});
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
  CHECK(datums.data(datums.index(2), mov::app::MenuListModel::ChosenRole)
            .toBool());
  CHECK(datums.chosenIndex() == 2);
  const mov::app::MenuListModel& products = *q.productMenu();
  CHECK(products.data(products.index(0), mov::app::MenuListModel::GroupRole) ==
        "Water level");
  CHECK(names(products).last() == "Wind");
  CHECK(products.data(products.index(products.count() - 1),
                      mov::app::MenuListModel::GroupRole) == "Meteorological");
  CHECK(q.rangeApplies());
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
    CHECK(q.productIndex() == -1);
    CHECK(q.datumIndex() == -1);
    CHECK(q.parameterNote().isEmpty());
    CHECK_FALSE(q.rangeApplies());
  }
  SECTION("a USGS site: the series menu is loading") {
    rig.selection.select(ref<Usgs>("USGS-07374000"));
    CHECK(q.seriesPending());
    CHECK(q.productMenu()->total() == 0);
    CHECK(q.parameterNote() == "Loading the site's series…");
    CHECK(q.rangeApplies());
  }
  SECTION("an NDBC station: the columns, none chosen; data since 1970") {
    rig.selection.select(ref<Ndbc>("42040"));
    CHECK_FALSE(q.seriesPending());
    CHECK(names(*q.productMenu()).first() == "Wind speed");
    CHECK(q.productIndex() == -1);  // the result's default column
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
    CHECK(std::holds_alternative<mov::view::ProjectStation>(
        q.state().request.station));
    CHECK(q.parameterNote() == "Every series of the file");
    CHECK_FALSE(q.rangeApplies());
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
  CHECK(q.rangeIndex() == 0);
  CHECK(q.rangeFits());
  const qint64 november = std::chrono::duration_cast<std::chrono::milliseconds>(
                              mov::test::app::mid_november().time_since_epoch())
                              .count();
  CHECK(q.rangeEndMs() == november);
  CHECK(q.rangeEndMs() - q.rangeStartMs() == 86'400'000);
  CHECK(q.rangeText() == "Last 24 hours");
  CHECK(q.rangeDescription() ==
        "Last 24 hours, Nov 14, 00:00 to Nov 15, 00:00 UTC");
  CHECK(q.presetSpans() ==
        QStringList{"Nov 14, 00:00 – now", "Nov 12, 00:00 – now",
                    "Nov 10, 00:00 – now", "Oct 16, 00:00 – now"});

  SECTION("a preset is a request edit") {
    const Signals s{q};
    q.chooseRange(1);
    CHECK(q.rangeIndex() == 1);
    CHECK(s.request == 1);
    CHECK(s.range == 1);
    q.chooseRange(3);
    CHECK(q.rangeEndMs() - q.rangeStartMs() == 30 * 86'400'000LL);
  }
  SECTION("the preset chosen already: nothing") {
    const Signals s{q};
    q.chooseRange(0);
    CHECK(s.request == 0);
    CHECK(s.range == 0);
  }
  SECTION("Custom fixes the range as it stands, then stays put") {
    q.chooseRange(1);
    const Signals s{q};
    q.chooseRange(4);
    CHECK(q.rangeIndex() == 4);
    CHECK(q.rangeEndMs() - q.rangeStartMs() == 3 * 86'400'000);
    CHECK(q.rangeText() == "Nov 12, 00:00 – Nov 15, 00:00");
    CHECK(s.request == 1);
    const qint64 start = q.rangeStartMs();
    rig.time.advance(1h);
    CHECK(q.rangeStartMs() == start);
  }
  SECTION("the Custom range from the date fields") {
    const Signals s{q};
    CHECK(q.setCustomRange(1'000, 61'000) == Query::RangeOutcome::Accepted);
    CHECK(q.rangeStartMs() == 1'000);
    CHECK(q.rangeEndMs() == 61'000);
    CHECK(s.request == 1);
    CHECK(q.setCustomRange(1'000, 61'000) == Query::RangeOutcome::Accepted);
    CHECK(s.request == 1);  // the same range: no edit
    CHECK(q.setCustomRange(61'000, 1'000) ==
          Query::RangeOutcome::EmptyOrInverted);
    CHECK(q.setCustomRange(0, mov::core::max_abs_time_ms + 1) ==
          Query::RangeOutcome::OutOfBounds);
    CHECK(s.request == 1);
  }
  SECTION("a row that is no row: nothing") {
    const Signals s{q};
    q.chooseRange(-1);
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
  CHECK(evening.toLongLong() == q.rangeEndMs());
  CHECK(q.parseInstant(QStringLiteral("2026-11-14 18:00")) == evening);
  CHECK_FALSE(q.parseInstant(QStringLiteral("tomorrow")).isValid());
  CHECK(q.formatInstant(q.rangeEndMs()) == "Nov 14, 2026 18:00");

  // Day numbers count from 1970-01-01 on the zone's calendar.
  const int day = q.today();
  CHECK(day == q.dayOfInstant(q.rangeEndMs()));
  const auto utc_day =
      std::chrono::floor<std::chrono::days>(mov::test::app::mid_november())
          .time_since_epoch()
          .count();
  CHECK(day == utc_day - 1);
  // The same time of day, three days earlier.
  CHECK(q.instantOnDay(day - 3, q.rangeEndMs()) ==
        q.rangeEndMs() - 3 * 86'400'000LL);
  CHECK(q.zoneNote() == "Times in CST (America/Chicago)");
  CHECK(q.zoneAbbreviation() == "CST");
}

TEST_CASE("a range that does not fit at the clock's now", "[app][query]") {
  const mov::core::Time far{
      std::chrono::milliseconds{mov::core::max_abs_time_ms}};
  Rig rig{{}, far + 2min};
  Query& q = rig.query;
  const Signals s{q};
  CHECK_FALSE(q.rangeFits());
  CHECK(q.rangeStartMs() == 0);
  CHECK(q.rangeEndMs() == 0);
  CHECK(q.rangeDescription() == "Last 24 hours");
  CHECK(q.presetSpans().first().isEmpty());
  q.chooseRange(4);  // Custom: nothing to fix
  CHECK(q.rangeIndex() == 0);
  CHECK(s.range == 0);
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
  SECTION("what is chosen, or no row: nothing") {
    const Signals s{q};
    q.chooseDatum(q.datumIndex());
    q.chooseProduct(q.productIndex());
    q.chooseProduct(-1);
    q.chooseProduct(q.productMenu()->total());
    q.chooseDatum(99);
    CHECK(s.request == 0);
    CHECK(s.choice == 0);
    CHECK(s.display == 0);
  }
}

TEST_CASE("units, zone and the NDBC column emit displayChanged",
          "[app][query]") {
  Rig rig;
  Query& q = rig.query;
  rig.selection.select(ref<Ndbc>("42040"));

  SECTION("units: the setting") {
    const Signals s{q};
    CHECK(Query::unitNames() == QStringList{"Metric", "English"});
    CHECK(q.unitIndex() == 0);
    q.chooseUnits(1);
    CHECK(q.unitIndex() == 1);
    CHECK(q.unit_system() == mov::core::UnitSystem::english);
    CHECK(rig.settings.current().preferences.display.units ==
          mov::core::UnitSystem::english);
    CHECK(s.display == 1);
    CHECK(s.units == 1);
    q.chooseUnits(1);
    q.chooseUnits(2);
    q.chooseUnits(-1);
    CHECK(s.display == 1);
  }
  SECTION("the NDBC column") {
    const Signals s{q};
    q.chooseProduct(row_of(*q.productMenu(), "Wave height"));
    CHECK(q.productIndex() == 3);
    CHECK(s.display == 1);
    CHECK(s.choice == 1);
    CHECK(s.request == 0);
  }
  SECTION("the zone, from the quick menu: the setting") {
    const Signals s{q};
    CHECK(q.quickZoneNames() == QStringList{"System (America/Chicago)", "UTC"});
    CHECK(q.quickZoneIndex() == 0);
    CHECK(q.zoneName() == "System (America/Chicago)");
    q.chooseQuickZone(1);
    CHECK(q.quickZoneIndex() == 1);
    CHECK(q.zoneName() == "UTC");
    CHECK(q.display_zone().id() == "UTC");
    CHECK(rig.settings.current().preferences.display.zone ==
          mov::view::DisplayZone{zone("UTC")});
    CHECK(s.display == 1);
    CHECK(s.zones == 1);
    CHECK(s.range == 1);  // the range's texts are in the zone
    q.chooseQuickZone(1);
    q.chooseQuickZone(2);
    q.chooseQuickZone(-1);
    CHECK(s.display == 1);
    q.chooseQuickZone(0);  // the system's again
    CHECK(q.display_zone() == QTimeZone{QTimeZone::LocalTime});
    CHECK(s.display == 2);
    CHECK(s.request == 0);
  }
}

TEST_CASE("the units and zone are the user's one setting", "[app][query]") {
  SECTION("the setting at the start: English in UTC") {
    const Rig rig{
        {.units = mov::core::UnitSystem::english, .zone = zone("UTC")}};
    CHECK(rig.query.unitIndex() == 1);
    CHECK(rig.query.display_zone().id() == "UTC");
    CHECK(rig.query.quickZoneIndex() == 1);
    CHECK(rig.query.zoneNote() == "Times in UTC");
    CHECK(rig.query.zoneAbbreviation() == "UTC");
  }
  SECTION("a zone neither the system's nor UTC joins the quick menu") {
    const Rig rig{{.zone = zone("America/Chicago")}};
    CHECK(rig.query.quickZoneNames() ==
          QStringList{"System (America/Chicago)", "UTC", "America/Chicago"});
    CHECK(rig.query.quickZoneIndex() == 2);
  }
  SECTION("Settings changes it: shown at once, nothing fetched") {
    Rig rig;
    const Signals s{rig.query};
    rig.settings.update([](mov::view::UserSettings& settings) {
      settings.preferences.display = {.units = mov::core::UnitSystem::english,
                                      .zone = zone("Etc/GMT+5")};
    });
    CHECK(rig.query.unitIndex() == 1);
    CHECK(rig.query.zoneName() == "Etc/GMT+5");
    CHECK(s.display == 1);
    CHECK(s.units == 1);
    CHECK(s.zones == 1);
    CHECK(s.request == 0);
    // Another setting: nothing here.
    rig.settings.update([](mov::view::UserSettings& settings) {
      settings.preferences.updates_enabled = false;
    });
    CHECK(s.display == 1);
  }
  SECTION("a zone the platform does not know: the system's") {
    const Rig rig{
        {.units = mov::core::UnitSystem::metric, .zone = zone("Nowhere/Land")}};
    CHECK(rig.query.state().display.zone ==
          mov::view::DisplayZone{mov::view::SystemZone{}});
    CHECK(rig.query.display_zone() == QTimeZone{QTimeZone::LocalTime});
    CHECK(rig.query.quickZoneIndex() == 0);
  }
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
    CHECK(q.productIndex() == 0);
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
    const auto& usgs =
        std::get<mov::view::UsgsChoice>(q.state().request.station);
    CHECK(usgs.series.and_then(&mov::view::UsgsSeriesMenu::chosen_series) ==
          by("00060"));
  }
}

TEST_CASE("a CO-OPS catalog installed later lists the selected station",
          "[app][query]") {
  Rig rig;
  Query& q = rig.query;
  rig.selection.select(ref<Coops>("8729840"));
  CHECK(q.productMenu()->total() == 0);
  CHECK(q.state().request.station ==
        mov::view::StationChoice{mov::view::CoopsUnlisted{
            .station = mov::test::providers::station<Coops>("8729840"),
            .reason = mov::view::UnlistedReason::no_catalog}});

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
