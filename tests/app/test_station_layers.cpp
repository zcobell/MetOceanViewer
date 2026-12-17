// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// StationLayers and its Data tab rows (docs/gui-design.md §5.2, §5.4,
// §6.6): installs, the counts per type in view, the shown types and the
// switches, rows that emit only what changed, and the camera's settled view
// reaching the counts through AppState's wiring.

#include <QAbstractItemModel>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <optional>
#include <vector>

#include "catalog_test_support.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/catalog_startup.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/settings_writer.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/station_type_list_model.hpp"
#include "mov/app/view_box.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/view/in_view.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/type_visibility.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::StationLayers;
using mov::app::StationTypeListModel;
using mov::test::app::catalog_of;
using mov::test::app::catalog_text;
using mov::test::app::Coops;
using mov::test::app::layer_of;
using mov::test::app::Ndbc;
using mov::test::app::ref;
using mov::test::app::Usgs;
namespace core = mov::core;
using ST = core::StationType;
using DS = core::DataSource;

/// Pensacola (water level, met), Dauphin Island (water level), Panama City
/// (predictions) on the Gulf coast; an air gap station in New York.
mov::app::SharedLayer<Coops> coops_layer() {
  return layer_of<Coops>(catalog_of<Coops>(catalog_text(
      "noaa_coops", "2026-10-15T12:00:00Z",
      R"({"id":"8729840","name":"Pensacola","lon":-87.2112,"lat":30.4044,"coops":{"observed":["six_minute"],"met":["wind"]}},
{"id":"8735180","name":"Dauphin Island","lon":-88.075,"lat":30.25,"coops":{"observed":["six_minute"]}},
{"id":"8517986","name":"Air gap","lon":-74.044831,"lat":40.606224,"coops":{"air_gap":true}},
{"id":"8729108","name":"Panama City","lon":-85.6669,"lat":30.1523,"coops":{"predictions":"any_interval"}})")));
}

/// A buoy and a fixed station in the Gulf.
mov::app::SharedLayer<Ndbc> ndbc_layer() {
  return layer_of<Ndbc>(catalog_of<Ndbc>(catalog_text(
      "ndbc", "2026-10-15T12:00:00Z",
      R"({"id":"42040","name":"a","lon":-88.237,"lat":29.207,"ndbc":{"platform_type":"buoy"}},
{"id":"SGOF1","name":"b","lon":-84.858,"lat":29.408,"ndbc":{"platform_type":"fixed"}})")));
}

/// A provider's counts, which must be known.
mov::view::InViewCounts known_counts(const StationLayers& layers, DS source) {
  const auto counts = layers.counts(source);
  REQUIRE(counts.has_value());
  return counts.value_or(mov::view::InViewCounts{});
}

/// The box of the degrees given.
core::MercatorBox degrees(double west, double east, double north,
                          double south) {
  const auto at = [](double lat, double lon) {
    return core::to_mercator(*core::Location::make({.lat = lat, .lon = lon}));
  };
  const core::MercatorPoint nw = at(north, west);
  const core::MercatorPoint se = at(south, east);
  return *core::MercatorBox::make({.west = nw.x(),
                                   .width = se.x() - nw.x(),
                                   .north = nw.y(),
                                   .south = se.y()});
}

/// The northern Gulf coast: every station above but New York's.
core::MercatorBox gulf() { return degrees(-90, -84, 31, 29); }

QVariant cell(const StationTypeListModel& model, int row, int role) {
  return model.data(model.index(row), role);
}

/// The row of a type, or of a provider.
int row_of(DS source, std::optional<ST> type = std::nullopt) {
  for (std::size_t i = 0; i < mov::view::network_rows.size(); ++i) {
    if (mov::view::network_rows[i] ==
        mov::view::NetworkRow{.source = source, .type = type}) {
      return static_cast<int>(i);
    }
  }
  FAIL("no such row");
  return -1;
}

/// The dataChanged() a model emits: each row and its roles.
struct ChangeLog {
  explicit ChangeLog(const QAbstractItemModel& model) {
    QObject::connect(&model, &QAbstractItemModel::dataChanged, &model,
                     [this](const QModelIndex& first, const QModelIndex& last,
                            const QList<int>& roles) {
                       for (int r = first.row(); r <= last.row(); ++r) {
                         changes.push_back({r, roles});
                       }
                     });
  }
  struct Change {
    int row;
    QList<int> roles;
  };
  std::vector<Change> changes;
};

}  // namespace

TEST_CASE("the rows before anything is installed", "[app][layers]") {
  StationLayers layers;
  const StationTypeListModel& rows = *layers.rows();
  REQUIRE(rows.rowCount(QModelIndex{}) == 10);
  CHECK(layers.shown() == mov::view::default_shown_types);
  CHECK(layers.coopsGeoJson().isEmpty());
  CHECK(layers.layer<Usgs>() == nullptr);
  CHECK(not layers.counts(DS::noaa_coops).has_value());

  const int coops = row_of(DS::noaa_coops);
  CHECK(cell(rows, coops, StationTypeListModel::ProviderRole) == "noaa_coops");
  CHECK(cell(rows, coops, StationTypeListModel::TypeRole) == QString{});
  CHECK(cell(rows, coops, StationTypeListModel::LabelRole) == "NOAA CO-OPS");
  CHECK(cell(rows, coops, StationTypeListModel::IsProviderRole) == true);
  // The predictions are off by default: CO-OPS is partly shown.
  CHECK(cell(rows, coops, StationTypeListModel::ShownRole) == false);
  CHECK(cell(rows, coops, StationTypeListModel::PartlyShownRole) == true);
  CHECK(cell(rows, coops, StationTypeListModel::CountKnownRole) == false);
  CHECK(not cell(rows, coops, StationTypeListModel::InViewRole).isValid());

  const int predictions = row_of(DS::noaa_coops, ST::coops_predictions);
  CHECK(cell(rows, predictions, StationTypeListModel::TypeRole) ==
        "predictions");
  CHECK(cell(rows, predictions, StationTypeListModel::LabelRole) ==
        "Tide predictions");
  CHECK(cell(rows, predictions, StationTypeListModel::IsProviderRole) == false);
  CHECK(cell(rows, predictions, StationTypeListModel::ShownRole) == false);
  const int usgs = row_of(DS::usgs);
  CHECK(cell(rows, usgs, StationTypeListModel::ShownRole) == true);
  CHECK(cell(rows, usgs, StationTypeListModel::PartlyShownRole) == false);

  // Not a row, not a role.
  CHECK(
      not rows.data(rows.index(10), StationTypeListModel::LabelRole).isValid());
  CHECK(not cell(rows, 0, Qt::DisplayRole).isValid());
  CHECK(rows.rowCount(rows.index(0)) == 0);
  CHECK(rows.roleNames().value(StationTypeListModel::InViewRole) == "inView");
}

TEST_CASE("counts per type in the view", "[app][layers]") {
  StationLayers layers;
  int coops_installed = 0;
  int ndbc_installed = 0;
  QObject::connect(&layers, &StationLayers::coopsInstalled, &layers,
                   [&] { ++coops_installed; });
  QObject::connect(&layers, &StationLayers::ndbcInstalled, &layers,
                   [&] { ++ndbc_installed; });
  const auto coops = coops_layer();
  layers.install<Coops>(coops);
  layers.install<Ndbc>(ndbc_layer());
  CHECK(coops_installed == 1);
  CHECK(ndbc_installed == 1);
  CHECK(layers.layer<Coops>() == coops);
  CHECK(layers.coopsGeoJson() == coops->geojson);
  CHECK(not layers.coopsGeoJson().isEmpty());
  // No view yet: no counts.
  CHECK(not layers.counts(DS::noaa_coops).has_value());

  layers.set_view(gulf());
  const mov::view::InViewCounts counts = known_counts(layers, DS::noaa_coops);
  CHECK(counts.of(ST::coops_water_level) == 2);
  CHECK(counts.of(ST::coops_met) == 1);
  CHECK(counts.of(ST::coops_air_gap) == 0);
  CHECK(counts.of(ST::coops_predictions) == 1);
  CHECK(counts.drawn == 2);  // Panama City's predictions are not shown
  // USGS has no layer: still unknown.
  CHECK(not layers.counts(DS::usgs).has_value());
  CHECK(not layers.counts(DS::user).has_value());  // not a provider row

  const StationTypeListModel& rows = *layers.rows();
  const auto in_view = [&](DS s, std::optional<ST> t = std::nullopt) {
    return cell(rows, row_of(s, t), StationTypeListModel::InViewRole);
  };
  CHECK(in_view(DS::noaa_coops) == 2);
  CHECK(in_view(DS::noaa_coops, ST::coops_water_level) == 2);
  CHECK(in_view(DS::noaa_coops, ST::coops_met) == 1);
  CHECK(in_view(DS::noaa_coops, ST::coops_air_gap) == 0);
  CHECK(in_view(DS::noaa_coops, ST::coops_predictions) == 1);
  CHECK(in_view(DS::ndbc) == 2);
  CHECK(in_view(DS::ndbc, ST::ndbc_buoy) == 1);
  CHECK(in_view(DS::ndbc, ST::ndbc_fixed) == 1);
  CHECK(not in_view(DS::usgs).isValid());
  CHECK(cell(rows, row_of(DS::usgs), StationTypeListModel::CountKnownRole) ==
        false);
  CHECK(cell(rows, row_of(DS::ndbc), StationTypeListModel::CountKnownRole) ==
        true);

  // New York only.
  layers.set_view(degrees(-75, -73, 41, 40));
  CHECK(in_view(DS::noaa_coops) == 1);
  CHECK(in_view(DS::noaa_coops, ST::coops_air_gap) == 1);
  CHECK(in_view(DS::ndbc) == 0);
}

TEST_CASE("a switch shows and hides types, and the counts follow",
          "[app][layers]") {
  StationLayers layers;
  layers.install<Coops>(coops_layer());
  layers.set_view(gulf());
  int shown_changes = 0;
  QObject::connect(&layers, &StationLayers::shownChanged, &layers,
                   [&] { ++shown_changes; });
  StationTypeListModel& rows = *layers.rows();
  const ChangeLog log{rows};

  // The user switches the predictions on (QML: rows.setShown(row, true)).
  rows.setShown(row_of(DS::noaa_coops, ST::coops_predictions), true);
  CHECK(shown_changes == 1);
  CHECK(layers.shown().contains(ST::coops_predictions));
  CHECK(layers.shownTypes() == QStringList{"water_level", "met", "air_gap",
                                           "predictions", "stream", "buoy",
                                           "fixed"});
  CHECK(known_counts(layers, DS::noaa_coops).drawn == 3);
  // Only what changed: the predictions' switch, and CO-OPS's switch, mixed
  // state and count. The type counts did not change.
  REQUIRE(log.changes.size() == 2);
  CHECK(log.changes[0].row == row_of(DS::noaa_coops));
  CHECK(log.changes[0].roles ==
        QList<int>{StationTypeListModel::ShownRole,
                   StationTypeListModel::PartlyShownRole,
                   StationTypeListModel::InViewRole});
  CHECK(log.changes[1].row == row_of(DS::noaa_coops, ST::coops_predictions));
  CHECK(log.changes[1].roles == QList<int>{StationTypeListModel::ShownRole});

  // The same again changes nothing.
  rows.setShown(row_of(DS::noaa_coops, ST::coops_predictions), true);
  CHECK(shown_changes == 1);
  CHECK(log.changes.size() == 2);

  // CO-OPS's switch off: all its types.
  rows.setShown(row_of(DS::noaa_coops), false);
  CHECK(shown_changes == 2);
  CHECK((layers.shown() & mov::view::types_of(DS::noaa_coops)).empty());
  CHECK(known_counts(layers, DS::noaa_coops).drawn == 0);
  CHECK(known_counts(layers, DS::noaa_coops).of(ST::coops_water_level) == 2);
  CHECK(cell(rows, row_of(DS::noaa_coops), StationTypeListModel::ShownRole) ==
        false);
  CHECK(cell(rows, row_of(DS::noaa_coops),
             StationTypeListModel::PartlyShownRole) == false);

  // Not a row: ignored.
  rows.setShown(-1, true);
  rows.setShown(10, true);
  CHECK(shown_changes == 2);
}

TEST_CASE("a recount emits only the rows whose count changed",
          "[app][layers]") {
  StationLayers layers;
  layers.install<Coops>(coops_layer());
  layers.install<Ndbc>(ndbc_layer());
  layers.set_view(gulf());
  const ChangeLog log{*layers.rows()};
  // A view east of Pensacola: Dauphin Island and the NDBC buoy leave it;
  // Pensacola, Panama City and SGOF1 stay.
  layers.set_view(degrees(-88, -84, 31, 29));
  std::vector<int> changed_rows;
  for (const auto& c : log.changes) {
    CHECK(c.roles == QList<int>{StationTypeListModel::InViewRole});
    changed_rows.push_back(c.row);
  }
  CHECK(changed_rows ==
        std::vector{row_of(DS::noaa_coops),
                    row_of(DS::noaa_coops, ST::coops_water_level),
                    row_of(DS::ndbc), row_of(DS::ndbc, ST::ndbc_buoy)});
  // The same view again: nothing.
  const std::size_t before = log.changes.size();
  layers.set_view(degrees(-88, -84, 31, 29));
  CHECK(log.changes.size() == before);
}

TEST_CASE("whether a station is in an installed catalog", "[app][layers]") {
  StationLayers layers;
  CHECK(not layers.in_catalog(ref<Coops>("8729840")));
  layers.install<Coops>(coops_layer());
  CHECK(layers.in_catalog(ref<Coops>("8729840")));
  CHECK(not layers.in_catalog(ref<Coops>("8000000")));
  CHECK(not layers.in_catalog(ref<Ndbc>("42040")));
  CHECK(not layers.in_catalog(mov::view::ProjectStationRef{
      .layer = mov::view::LayerId{1}, .station = 0}));
}

TEST_CASE("the camera's settled view reaches the counts", "[app][layers]") {
  // AppState wires MapCamera::settled to StationLayers (§4.1).
  mov::test::app::RefreshRig rig{mov::test::app::active_stations};
  const mov::app::SettingsReport report{};
  mov::app::SettingsStore store{mov::view::UserSettings{}};
  const mov::app::SettingsWriter writer{
      store, rig.time, rig.dir / "settings.ini", mov::view::UserSettings{}};
  mov::app::AppState state{{.clock = rig.time,
                            .timer_source = rig.time,
                            .settings_report = report,
                            .settings_writer = writer,
                            .catalogs = rig.store,
                            .network = *rig.fake.network,
                            .read_usgs_key = mov::app::no_usgs_key}};
  StationLayers& layers = *state.stationLayers();
  layers.install<Coops>(coops_layer());
  const mov::app::ViewBox box{
      .north_west = mov::app::GeoPoint{.lat = 31, .lon = -90},
      .south_east = mov::app::GeoPoint{.lat = 29, .lon = -84},
      .width_px = 600,
      .height_px = 300};
  state.mapCamera()->setView(box);
  CHECK(not layers.counts(DS::noaa_coops).has_value());
  rig.time.advance(mov::app::MapCamera::settle_delay);
  REQUIRE(layers.counts(DS::noaa_coops).has_value());
  CHECK(known_counts(layers, DS::noaa_coops).drawn == 2);
}
