// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Query tab's view-model (mov/app/query.hpp; docs/gui-design.md §4.7):
// its menus and defaults per provider and station type as the selection
// changes, requestEdited for the range, product, datum and series,
// displayChanged for the units, zone and NDBC column, adopt emitting
// neither, the zone menu built on the pool, and the user's defaults.

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <optional>
#include <string_view>
#include <variant>

#include "catalog_test_support.hpp"
#include "mov/app/query.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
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
  return catalog_of<Coops>(catalog_text(
      "noaa_coops",
      R"({"id":"8729840","name":"Pensacola","lon":-87.2112,"lat":30.4044,"coops":{"observed":["six_minute","hourly"],"met":["wind"],"predictions":"any_interval","datums_offered":["MHHW","MSL","MLLW","NAVD88"],"datums":{"MHHW":0.195,"MLLW":-0.188,"NAVD88":-0.09}}},
{"id":"8735180","name":"Met","lon":-88.075,"lat":30.25,"coops":{"met":["air_temperature","air_pressure"],"predictions":"any_interval"}},
{"id":"8517986","name":"Air gap","lon":-74.044831,"lat":40.606224,"coops":{"air_gap":true}},
{"id":"8729108","name":"Panama City","lon":-85.6669,"lat":30.1523,"coops":{"predictions":"any_interval"}})"));
}

/// The parts a Query listens to, and the Query, seeded with `defaults`.
struct Rig {
  explicit Rig(const mov::view::DisplayChoice& defaults = {})
      : query{selection, layers, time, defaults} {}

  mov::test::ManualTime time{mov::test::app::mid_november()};
  mov::app::Selection selection;
  mov::app::StationLayers layers;
  Query query;
};

QString chosen(const QStringList& names, int index) {
  return index < 0 ? QString{} : names.at(index);
}

int row_of(const QStringList& names, std::string_view name) {
  const auto row = names.indexOf(
      QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())));
  REQUIRE(row >= 0);
  return static_cast<int>(row);
}

}  // namespace

TEST_CASE("the CO-OPS menus and defaults follow the selected station type",
          "[app][query]") {
  Rig rig;
  rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
  Query& q = rig.query;
  const auto starts_at = [&](std::string_view id, std::string_view product,
                             std::string_view datum, bool applies) {
    INFO(id);
    rig.selection.select(ref<Coops>(id));
    CHECK(chosen(q.productNames(), q.productIndex()) ==
          QString::fromUtf8(product.data(),
                            static_cast<qsizetype>(product.size())));
    CHECK(
        chosen(q.datumNames(), q.datumIndex()) ==
        QString::fromUtf8(datum.data(), static_cast<qsizetype>(datum.size())));
    CHECK(q.datumApplies() == applies);
    CHECK_FALSE(q.seriesPending());
  };
  starts_at("8729840", "Observed vs predicted, 6 min", "MLLW", true);
  starts_at("8735180", "Air pressure", "MSL", false);
  starts_at("8517986", "Air gap", "MSL", false);
  starts_at("8729108", "Predicted water level, 6 min", "MSL", true);

  rig.selection.select(ref<Coops>("8729840"));
  CHECK(q.datumNames() == QStringList{"MHHW", "MSL", "MLLW", "NAVD88", "STND"});
  CHECK(q.datumDetails().at(2) == "Mean lower low water");
  CHECK(q.productNames().size() == q.productDetails().size());
}

TEST_CASE("USGS, NDBC and project stations have their own menus",
          "[app][query]") {
  Rig rig;
  const Query& q = rig.query;
  // Nothing selected: no menus.
  CHECK(q.productNames().isEmpty());
  CHECK(q.datumNames().isEmpty());
  CHECK(q.productIndex() == -1);
  CHECK(q.datumIndex() == -1);

  rig.selection.select(ref<Usgs>("USGS-07374000"));
  CHECK(q.seriesPending());
  CHECK(q.productNames().isEmpty());

  rig.selection.select(ref<Ndbc>("42040"));
  CHECK_FALSE(q.seriesPending());
  CHECK(q.productNames().first() == "Wind speed");
  CHECK(q.productIndex() == -1);  // the result's default column
  CHECK(q.datumNames().isEmpty());
  CHECK_FALSE(q.datumApplies());

  rig.selection.select(mov::view::ProjectStationRef{
      .layer = mov::view::LayerId{1}, .station = 0});
  CHECK(q.productNames().isEmpty());
  CHECK(std::holds_alternative<mov::view::ProjectStation>(q.state().station));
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

TEST_CASE("the range, product and datum emit requestEdited", "[app][query]") {
  Rig rig;
  rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
  rig.selection.select(ref<Coops>("8729840"));
  Query& q = rig.query;
  const Signals s{q};

  SECTION("range rows and the Custom range") {
    CHECK(q.rangeNames() == QStringList{"24 h", "3 d", "5 d", "Custom"});
    CHECK(q.rangeIndex() == 0);
    // 2026-11-15T00:00:00Z: the 24 hours before it.
    const qint64 end = q.rangeEndMs();
    CHECK(end == std::chrono::duration_cast<std::chrono::milliseconds>(
                     mov::test::app::mid_november().time_since_epoch())
                     .count());
    CHECK(end - q.rangeStartMs() == 86'400'000);
    q.chooseRange(0);  // chosen already
    CHECK(s.request == 0);
    q.chooseRange(1);
    CHECK(q.rangeIndex() == 1);
    CHECK(s.request == 1);
    CHECK(s.range == 1);
    q.chooseRange(3);  // Custom: the 3 days as they stand
    CHECK(q.rangeIndex() == 3);
    CHECK(q.rangeEndMs() - q.rangeStartMs() == 3 * 86'400'000);
    CHECK(s.request == 2);
    // A Custom range stays put as the clock moves.
    const qint64 start = q.rangeStartMs();
    rig.time.advance(1h);
    CHECK(q.rangeStartMs() == start);
    CHECK(q.setCustomRange(1'000, 61'000));
    CHECK(q.rangeStartMs() == 1'000);
    CHECK(q.rangeEndMs() == 61'000);
    CHECK(s.request == 3);
    CHECK_FALSE(q.setCustomRange(61'000, 1'000));
    CHECK(q.setCustomRange(1'000, 61'000));  // the same: no edit
    q.chooseRange(-1);
    q.chooseRange(4);
    CHECK(s.request == 3);
    CHECK(s.range == 3);
  }
  SECTION("product and datum rows") {
    q.chooseProduct(row_of(q.productNames(), "Wind"));
    CHECK(s.request == 1);
    CHECK(s.choice == 1);
    CHECK_FALSE(q.datumApplies());
    q.chooseDatum(row_of(q.datumNames(), "NAVD88"));
    CHECK(s.request == 2);
    CHECK(chosen(q.datumNames(), q.datumIndex()) == "NAVD88");
    q.chooseDatum(row_of(q.datumNames(), "NAVD88"));
    q.chooseProduct(-1);
    q.chooseProduct(static_cast<int>(q.productNames().size()));
    q.chooseDatum(99);
    CHECK(s.request == 2);
    CHECK(s.display == 0);
  }
}

TEST_CASE("units, zone and the NDBC column emit displayChanged",
          "[app][query]") {
  Rig rig;
  Query& q = rig.query;
  rig.selection.select(ref<Ndbc>("42040"));
  const Signals s{q};

  CHECK(q.unitNames() == QStringList{"Metric", "English"});
  CHECK(q.unitIndex() == 0);
  q.chooseUnits(1);
  CHECK(q.unitIndex() == 1);
  CHECK(q.unit_system() == mov::core::UnitSystem::english);
  q.chooseUnits(1);
  q.chooseUnits(2);
  q.chooseUnits(-1);
  CHECK(s.display == 1);
  CHECK(s.units == 1);

  q.chooseProduct(row_of(q.productNames(), "Wave height"));
  CHECK(q.productIndex() == 1);
  CHECK(s.display == 2);
  CHECK(s.choice == 1);

  REQUIRE(mov::test::drive_until([&] { return q.zones_built(); }, 10s));
  const int utc = row_of(q.zoneNames(), "UTC");
  q.chooseZone(utc);
  CHECK(q.zoneIndex() == utc);
  CHECK(q.display_zone().id() == "UTC");
  CHECK(s.display == 3);
  q.chooseZone(utc);
  q.chooseZone(static_cast<int>(q.zoneNames().size()));
  CHECK(s.display == 3);
  q.chooseZone(0);  // the system's again
  CHECK(q.display_zone() == QTimeZone::systemTimeZone());
  CHECK(s.display == 4);
  CHECK(s.request == 0);
}

TEST_CASE("the zone menu: the system's zone, then the platform's",
          "[app][query]") {
  Rig rig;
  Query& q = rig.query;
  const Signals s{q};
  // Before the pool's list: the system zone alone.
  if (not q.zones_built()) {
    CHECK(q.zoneNames().size() == 1);
  }
  CHECK(q.zoneIndex() == 0);
  REQUIRE(mov::test::drive_until([&] { return q.zones_built(); }, 10s));
  const QStringList names = q.zoneNames();
  CHECK(names.first() ==
        "System (" + QString::fromUtf8(QTimeZone::systemTimeZoneId()) + ")");
  CHECK(names.size() > 2);
  CHECK(names.contains("UTC"));
  CHECK(q.zoneIndex() == 0);
  CHECK(s.zones <= 1);
  CHECK(s.display == 0);
}

TEST_CASE("adopt installs the USGS series and emits neither signal",
          "[app][query]") {
  Rig rig;
  Query& q = rig.query;
  rig.selection.select(ref<Usgs>("USGS-07374000"));
  const Signals s{q};
  const auto river =
      site({{.id = 'a', .code = "00060"}, {.id = 'b', .code = "00065"}});

  // The series of a site no longer selected: nothing at all.
  q.adopt(site_id("USGS-01646500"), river, by("00065"));
  CHECK(q.seriesPending());
  CHECK(s.menus == 0);

  q.adopt(site_id("USGS-07374000"), river, by("00065"));
  CHECK_FALSE(q.seriesPending());
  CHECK(q.productNames() == QStringList{"name of 00065", "name of 00060"});
  CHECK(q.productIndex() == 0);
  CHECK(s.menus == 1);
  CHECK(s.choice == 1);
  // No edge back to SelectionFetch (§4.1 ★).
  CHECK(s.request == 0);
  CHECK(s.display == 0);

  // The user's choice of series is a request edit.
  q.chooseProduct(1);
  CHECK(s.request == 1);
  const auto& usgs = std::get<mov::view::UsgsQuery>(q.state().station);
  CHECK(usgs.series.and_then(&mov::view::UsgsSeriesMenu::chosen) ==
        by("00060"));
}

TEST_CASE("the user's defaults seed the units and the zone", "[app][query]") {
  SECTION("English in UTC") {
    const auto utc = mov::view::ZoneId::make("UTC");
    REQUIRE(utc.has_value());
    Rig rig{{.units = mov::core::UnitSystem::english, .zone = *utc}};
    CHECK(rig.query.unitIndex() == 1);
    CHECK(rig.query.display_zone().id() == "UTC");
    CHECK(rig.query.zoneNames().contains("UTC"));
    REQUIRE(
        mov::test::drive_until([&] { return rig.query.zones_built(); }, 10s));
    CHECK(rig.query.zoneNames().at(rig.query.zoneIndex()) == "UTC");
  }
  SECTION("a zone the platform does not know: the system's") {
    const auto nowhere = mov::view::ZoneId::make("Nowhere/Land");
    REQUIRE(nowhere.has_value());
    const Rig rig{{.units = mov::core::UnitSystem::metric, .zone = *nowhere}};
    CHECK(rig.query.state().display.zone ==
          mov::view::DisplayZone{mov::view::SystemZone{}});
    CHECK(rig.query.display_zone() == QTimeZone::systemTimeZone());
    CHECK(rig.query.zoneIndex() == 0);
  }
}

TEST_CASE("a CO-OPS catalog installed later lists the selected station",
          "[app][query]") {
  Rig rig;
  const Query& q = rig.query;
  rig.selection.select(ref<Coops>("8729840"));
  CHECK(q.productNames().isEmpty());
  CHECK(std::holds_alternative<mov::view::CoopsUnlisted>(q.state().station));
  const Signals s{q};

  // Another provider's catalog: nothing.
  rig.layers.install<Ndbc>(layer_of<Ndbc>(mov::test::app::two_ndbc_stations()));
  CHECK(s.menus == 0);

  rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
  CHECK(chosen(q.productNames(), q.productIndex()) ==
        "Observed vs predicted, 6 min");
  CHECK(s.menus == 1);
  CHECK(s.request == 1);  // now there is a request to make

  // The same catalog again: nothing changes.
  rig.layers.install<Coops>(layer_of<Coops>(coops_stations()));
  CHECK(s.menus == 1);
  CHECK(s.request == 1);
}
