// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Query tab's view-model (mov/app/query.hpp; docs/gui-design.md §4.7):
// its menus and defaults per provider and station type as the selection
// changes, requestEdited for the range, product, datum and series,
// displayChanged for the units, zone and NDBC column, adopt emitting
// neither, the zone menu from the ZoneSource, and the user's defaults.

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "mov/app/query.hpp"
#include "mov/app/selection.hpp"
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

/// The parts a Query listens to, and the Query, seeded with `defaults`.
struct Rig {
  explicit Rig(const mov::view::DisplayChoice& defaults = {},
               mov::core::Time now = mov::test::app::mid_november())
      : time{now}, query{selection, layers, time, zones, defaults} {}

  mov::test::ManualTime time;
  mov::test::FakeZones zones{known_zones()};
  mov::app::Selection selection;
  mov::app::StationLayers layers;
  Query query;
};

QString chosen(const QStringList& names, int index) {
  return index < 0 ? QString{} : names.at(index);
}

int row_of(const QStringList& names, std::string_view name) {
  const auto row = names.indexOf(qs(name));
  REQUIRE(row >= 0);
  return static_cast<int>(row);
}

/// Waits for the zone menu the test released to arrive.
void arrive(const Signals& s) {
  REQUIRE(mov::test::drive_until([&] { return s.zones == 1; }, 1s));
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
  const Query& q = rig.query;
  const auto starts_at = [&](std::string_view id, const Start& start) {
    INFO(id);
    rig.selection.select(ref<Coops>(id));
    CHECK(chosen(q.productNames(), q.productIndex()) == qs(start.product));
    CHECK(chosen(q.datumNames(), q.datumIndex()) == qs(start.datum));
    CHECK(q.datumApplies() == start.datum_applies);
    CHECK_FALSE(q.seriesPending());
  };
  starts_at("8729840", {.product = "Observed vs predicted, 6 min",
                        .datum = "MLLW",
                        .datum_applies = true});
  starts_at(
      "8735180",
      {.product = "Air pressure", .datum = "MSL", .datum_applies = false});
  starts_at("8517986",
            {.product = "Air gap", .datum = "MSL", .datum_applies = false});
  starts_at("8729108", {.product = "Predicted water level, 6 min",
                        .datum = "MSL",
                        .datum_applies = true});

  rig.selection.select(ref<Coops>("8729840"));
  CHECK(q.datumNames() == QStringList{"MHHW", "MSL", "MLLW", "NAVD88", "STND"});
  CHECK(q.datumDetails().at(2) == "Mean lower low water");
  CHECK(q.productNames().size() == q.productDetails().size());
}

TEST_CASE("USGS, NDBC and project stations have their own menus",
          "[app][query]") {
  Rig rig;
  const Query& q = rig.query;
  SECTION("nothing selected: no menus") {
    CHECK(q.productNames().isEmpty());
    CHECK(q.datumNames().isEmpty());
    CHECK(q.productIndex() == -1);
    CHECK(q.datumIndex() == -1);
  }
  SECTION("a USGS site: the series menu is loading") {
    rig.selection.select(ref<Usgs>("USGS-07374000"));
    CHECK(q.seriesPending());
    CHECK(q.productNames().isEmpty());
  }
  SECTION("an NDBC station: the columns, none chosen") {
    rig.selection.select(ref<Ndbc>("42040"));
    CHECK_FALSE(q.seriesPending());
    CHECK(q.productNames().first() == "Wind speed");
    CHECK(q.productIndex() == -1);  // the result's default column
    CHECK(q.datumNames().isEmpty());
    CHECK_FALSE(q.datumApplies());
  }
  SECTION("a project station: no menus") {
    rig.selection.select(mov::view::ProjectStationRef{
        .layer = mov::view::LayerId{1}, .station = 0});
    CHECK(q.productNames().isEmpty());
    CHECK(std::holds_alternative<mov::view::ProjectStation>(
        q.state().request.station));
  }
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
  Rig rig;
  Query& q = rig.query;
  CHECK(Query::rangeNames() == QStringList{"24 h", "3 d", "5 d", "Custom"});
  CHECK(q.rangeIndex() == 0);
  CHECK(q.rangeFits());
  const qint64 november = std::chrono::duration_cast<std::chrono::milliseconds>(
                              mov::test::app::mid_november().time_since_epoch())
                              .count();
  CHECK(q.rangeEndMs() == november);
  CHECK(q.rangeEndMs() - q.rangeStartMs() == 86'400'000);

  SECTION("a preset is a request edit") {
    const Signals s{q};
    q.chooseRange(1);
    CHECK(q.rangeIndex() == 1);
    CHECK(s.request == 1);
    CHECK(s.range == 1);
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
    q.chooseRange(3);
    CHECK(q.rangeIndex() == 3);
    CHECK(q.rangeEndMs() - q.rangeStartMs() == 3 * 86'400'000);
    CHECK(s.request == 1);
    const qint64 start = q.rangeStartMs();
    rig.time.advance(1h);
    CHECK(q.rangeStartMs() == start);
  }
  SECTION("the Custom range from the date fields") {
    const Signals s{q};
    CHECK(q.setCustomRange(1'000, 61'000) == Query::RangeOutcome::accepted);
    CHECK(q.rangeStartMs() == 1'000);
    CHECK(q.rangeEndMs() == 61'000);
    CHECK(s.request == 1);
    CHECK(q.setCustomRange(1'000, 61'000) == Query::RangeOutcome::accepted);
    CHECK(s.request == 1);  // the same range: no edit
    CHECK(q.setCustomRange(61'000, 1'000) ==
          Query::RangeOutcome::empty_or_inverted);
    CHECK(q.setCustomRange(0, mov::core::max_abs_time_ms + 1) ==
          Query::RangeOutcome::out_of_bounds);
    CHECK(s.request == 1);
  }
  SECTION("a row that is no row: nothing") {
    const Signals s{q};
    q.chooseRange(-1);
    q.chooseRange(4);
    CHECK(s.request == 0);
    CHECK(s.range == 0);
  }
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
  q.chooseRange(3);  // Custom: nothing to fix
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
    q.chooseProduct(row_of(q.productNames(), "Wind"));
    CHECK(s.request == 1);
    CHECK(s.choice == 1);
    CHECK_FALSE(q.datumApplies());
  }
  SECTION("a datum the product takes") {
    const Signals s{q};
    q.chooseDatum(row_of(q.datumNames(), "NAVD88"));
    CHECK(s.request == 1);
    CHECK(s.choice == 1);
    CHECK(chosen(q.datumNames(), q.datumIndex()) == "NAVD88");
  }
  SECTION("a datum while the product takes none: the choice only") {
    q.chooseProduct(row_of(q.productNames(), "Wind"));
    const Signals s{q};
    q.chooseDatum(row_of(q.datumNames(), "NAVD88"));
    CHECK(s.request == 0);
    CHECK(s.choice == 1);
    CHECK(chosen(q.datumNames(), q.datumIndex()) == "NAVD88");
  }
  SECTION("what is chosen, or no row: nothing") {
    const Signals s{q};
    q.chooseDatum(q.datumIndex());
    q.chooseProduct(q.productIndex());
    q.chooseProduct(-1);
    q.chooseProduct(static_cast<int>(q.productNames().size()));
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

  SECTION("units") {
    const Signals s{q};
    CHECK(Query::unitNames() == QStringList{"Metric", "English"});
    CHECK(q.unitIndex() == 0);
    q.chooseUnits(1);
    CHECK(q.unitIndex() == 1);
    CHECK(q.unit_system() == mov::core::UnitSystem::english);
    CHECK(s.display == 1);
    CHECK(s.units == 1);
    q.chooseUnits(1);
    q.chooseUnits(2);
    q.chooseUnits(-1);
    CHECK(s.display == 1);
  }
  SECTION("the NDBC column") {
    const Signals s{q};
    q.chooseProduct(row_of(q.productNames(), "Wave height"));
    CHECK(q.productIndex() == 1);
    CHECK(s.display == 1);
    CHECK(s.choice == 1);
    CHECK(s.request == 0);
  }
  SECTION("the zone") {
    const Signals s{q};
    rig.zones.release();
    arrive(s);
    q.chooseZone(row_of(q.zoneNames(), "UTC"));
    CHECK(chosen(q.zoneNames(), q.zoneIndex()) == "UTC");
    CHECK(q.display_zone().id() == "UTC");
    CHECK(s.display == 1);
    q.chooseZone(q.zoneIndex());
    q.chooseZone(static_cast<int>(q.zoneNames().size()));
    CHECK(s.display == 1);
    q.chooseZone(0);  // the system's again
    CHECK(q.display_zone() == QTimeZone{QTimeZone::LocalTime});
    CHECK(s.display == 2);
    CHECK(s.request == 0);
  }
}

TEST_CASE("the zone menu from the zone source", "[app][query]") {
  SECTION("before it arrives: the system zone alone") {
    const Rig rig;
    CHECK(rig.query.zoneNames() == QStringList{"System (America/Chicago)"});
    CHECK(rig.query.zoneIndex() == 0);
    CHECK(rig.query.display_zone() == QTimeZone{QTimeZone::LocalTime});
  }
  SECTION("then the system zone, UTC, and the ids in order, once") {
    Rig rig;
    const Signals s{rig.query};
    rig.zones.release();
    arrive(s);
    CHECK(rig.query.zoneNames() == QStringList{"System (America/Chicago)",
                                               "UTC", "America/Chicago",
                                               "Etc/GMT+5"});
    CHECK(rig.query.zoneIndex() == 0);
    CHECK(s.zones == 1);
    CHECK(s.display == 0);
  }
  SECTION("a menu that could not be built: the system zone alone") {
    Rig rig;
    const Signals s{rig.query};
    rig.zones.release({});
    arrive(s);
    CHECK(rig.query.zoneNames() == QStringList{"System (America/Chicago)"});
  }
  SECTION("a zone listed but not known here is refused") {
    Rig rig;
    const Signals s{rig.query};
    rig.zones.release({mov::view::SystemZone{}, zone("Nowhere/Land")});
    arrive(s);
    rig.query.chooseZone(1);
    CHECK(rig.query.zoneIndex() == 0);
    CHECK(s.display == 0);
  }
}

TEST_CASE("the user's defaults seed the units and the zone", "[app][query]") {
  SECTION("English in UTC") {
    const Rig rig{
        {.units = mov::core::UnitSystem::english, .zone = zone("UTC")}};
    CHECK(rig.query.unitIndex() == 1);
    CHECK(rig.query.display_zone().id() == "UTC");
    // Before the menu: the system zone and the user's.
    CHECK(rig.query.zoneNames() ==
          QStringList{"System (America/Chicago)", "UTC"});
    CHECK(rig.query.zoneIndex() == 1);
  }
  SECTION("a zone the menu lacks is put after the system zone") {
    Rig rig{{.units = mov::core::UnitSystem::metric, .zone = zone("UTC")}};
    const Signals s{rig.query};
    rig.zones.release({mov::view::SystemZone{}, zone("America/Chicago")});
    arrive(s);
    CHECK(rig.query.zoneNames() ==
          QStringList{"System (America/Chicago)", "UTC", "America/Chicago"});
    CHECK(rig.query.zoneIndex() == 1);
  }
  SECTION("a zone the platform does not know: the system's") {
    const Rig rig{
        {.units = mov::core::UnitSystem::metric, .zone = zone("Nowhere/Land")}};
    CHECK(rig.query.state().display.zone ==
          mov::view::DisplayZone{mov::view::SystemZone{}});
    CHECK(rig.query.display_zone() == QTimeZone{QTimeZone::LocalTime});
    CHECK(rig.query.zoneIndex() == 0);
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
    CHECK(q.productNames() == QStringList{"name of 00065", "name of 00060"});
    CHECK(q.productIndex() == 0);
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
  const Query& q = rig.query;
  rig.selection.select(ref<Coops>("8729840"));
  CHECK(q.productNames().isEmpty());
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
    CHECK(chosen(q.productNames(), q.productIndex()) ==
          "Observed vs predicted, 6 min");
    CHECK(s.menus == 1);
    CHECK(s.request == 1);
    // The same catalog again: nothing changes.
    rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
    CHECK(s.menus == 1);
    CHECK(s.request == 1);
  }
}
