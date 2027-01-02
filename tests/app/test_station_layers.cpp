// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// StationLayers and its Data panel rows (docs/gui-design.md §5.2, §5.4,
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
#include <QtCore/QtTypes>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/network_tree_list_model.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/view_box.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/test/type_sets.hpp"
#include "mov/view/group_states.hpp"
#include "mov/view/in_view.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/network_tree.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/type_states.hpp"
#include "mov/view/type_visibility.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::NetworkTreeListModel;
using mov::app::StationLayers;
using mov::test::app::catalog_of;
using mov::test::app::catalog_text;
using mov::test::app::Coops;
using mov::test::app::degrees;
using mov::test::app::layer_of;
using mov::test::app::Ndbc;
using mov::test::app::ref;
using mov::test::app::Usgs;
namespace core = mov::core;
using ST = core::StationType;
using DS = core::DataSource;

/// The four CO-OPS stations of mov/test/catalogs.hpp.
mov::app::SharedLayer<Coops> coops_layer() {
  return layer_of<Coops>(catalog_of<Coops>(
      catalog_text("noaa_coops", mov::test::app::four_coops_stations)));
}

/// A buoy and a fixed station in the Gulf.
mov::app::SharedLayer<Ndbc> ndbc_layer() {
  return layer_of<Ndbc>(catalog_of<Ndbc>(catalog_text(
      "ndbc", "2026-10-15T12:00:00Z",
      R"({"id":"42040","name":"a","lon":-88.237,"lat":29.207,"ndbc":{"platform_type":"buoy"}},
{"id":"SGOF1","name":"b","lon":-84.858,"lat":29.408,"ndbc":{"platform_type":"fixed"}})")));
}

/// P's counts, which must be known.
template <class P>
mov::view::InViewCounts known_counts(const StationLayers& layers) {
  const auto& counts = layers.counts<P>();
  REQUIRE(counts.has_value());
  return counts.value_or(mov::view::InViewCounts{});
}

/// The northern Gulf coast: every station above but New York's.
core::MercatorBox gulf() { return degrees(-90, -84, 31, 29); }

QVariant cell(const NetworkTreeListModel& model, int row, int role) {
  return model.data(model.index(row), role);
}

NetworkTreeListModel::Coverage coverage(const NetworkTreeListModel& model,
                                        int row) {
  return cell(model, row, NetworkTreeListModel::CoverageRole)
      .value<NetworkTreeListModel::Coverage>();
}

QString to_qstring(std::string_view s) {
  return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

/// The row of a type, or of a provider, in a StationLayers' rows with
/// every group open (as at first: one region, every network open).
int row_of(DS source, std::optional<ST> type = std::nullopt) {
  StationLayers layers;
  const NetworkTreeListModel& rows = *layers.network_tree();
  const QString provider = to_qstring(core::to_token(source));
  const QString token = type ? to_qstring(core::to_token(*type)) : QString{};
  for (int i = 0; i < rows.rowCount(QModelIndex{}); ++i) {
    if (cell(rows, i, NetworkTreeListModel::ProviderRole) == provider and
        cell(rows, i, NetworkTreeListModel::TypeRole) == token) {
      return i;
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
  const NetworkTreeListModel& rows = *layers.network_tree();
  REQUIRE(rows.rowCount(QModelIndex{}) == 10);
  CHECK(layers.shown() == mov::view::default_shown_types);
  CHECK(layers.source<Coops>().geoJson().isEmpty());
  CHECK(layers.layer<Usgs>() == nullptr);
  CHECK(not layers.counts<Coops>().has_value());

  const int coops = row_of(DS::noaa_coops);
  CHECK(cell(rows, coops, NetworkTreeListModel::ProviderRole) == "noaa_coops");
  CHECK(cell(rows, coops, NetworkTreeListModel::TypeRole) == QString{});
  CHECK(cell(rows, coops, NetworkTreeListModel::LabelRole) == "NOAA CO-OPS");
  CHECK(cell(rows, coops, NetworkTreeListModel::KindRole)
            .value<NetworkTreeListModel::RowKind>() ==
        NetworkTreeListModel::RowKind::Network);
  // One region: no region level, every network open.
  CHECK(cell(rows, coops, NetworkTreeListModel::DepthRole) == 0);
  CHECK(cell(rows, coops, NetworkTreeListModel::ExpandableRole) == true);
  CHECK(cell(rows, coops, NetworkTreeListModel::ExpandedRole) == true);
  CHECK(cell(rows, coops, NetworkTreeListModel::CaptionRole) == QString{});
  CHECK(cell(rows, coops, NetworkTreeListModel::CountryRole) == QString{});
  CHECK_FALSE(rows.regionLevel());
  CHECK(rows.networkCount() == 3);
  // The predictions are off by default: CO-OPS is partly shown.
  CHECK(coverage(rows, coops) == NetworkTreeListModel::Coverage::PartlyShown);
  CHECK(cell(rows, coops, NetworkTreeListModel::CountKnownRole) == false);
  CHECK(not cell(rows, coops, NetworkTreeListModel::InViewRole).isValid());

  const int predictions = row_of(DS::noaa_coops, ST::coops_predictions);
  CHECK(cell(rows, predictions, NetworkTreeListModel::TypeRole) ==
        "noaa_coops.predictions");
  CHECK(cell(rows, predictions, NetworkTreeListModel::LabelRole) ==
        "Tide predictions");
  CHECK(cell(rows, predictions, NetworkTreeListModel::KindRole)
            .value<NetworkTreeListModel::RowKind>() ==
        NetworkTreeListModel::RowKind::Type);
  CHECK(cell(rows, predictions, NetworkTreeListModel::ProviderRole) ==
        "noaa_coops");
  CHECK(cell(rows, predictions, NetworkTreeListModel::DepthRole) == 1);
  CHECK(cell(rows, predictions, NetworkTreeListModel::ExpandableRole) == false);
  CHECK(coverage(rows, predictions) == NetworkTreeListModel::Coverage::Hidden);
  const int usgs = row_of(DS::usgs);
  CHECK(coverage(rows, usgs) == NetworkTreeListModel::Coverage::Shown);

  // Not a row, not a role.
  CHECK(
      not rows.data(rows.index(10), NetworkTreeListModel::LabelRole).isValid());
  CHECK(not cell(rows, 0, Qt::DisplayRole).isValid());
  CHECK(rows.rowCount(rows.index(0)) == 0);
  CHECK(rows.roleNames().value(NetworkTreeListModel::InViewRole) == "inView");
}

TEST_CASE("one map source per catalog provider, by its token",
          "[app][layers]") {
  StationLayers layers;
  std::vector<const mov::app::LayerSource*> seen;
  for (const mov::view::NetworkInfo& row : mov::view::network_table) {
    const std::string_view token = core::to_token(row.source);
    const mov::app::LayerSource* const source = layers.source(
        QString::fromUtf8(token.data(), static_cast<qsizetype>(token.size())));
    REQUIRE(source != nullptr);
    CHECK(source->geoJson().isEmpty());
    // Owned by the layers, so QML never takes it.
    CHECK(source->parent() == &layers);
    CHECK(std::ranges::find(seen, source) == seen.end());
    seen.push_back(source);
  }
  // A token of no catalog provider, or of none at all.
  CHECK(layers.source(QStringLiteral("harmonics")) == nullptr);
  CHECK(layers.source(QStringLiteral("bom")) == nullptr);
  CHECK(layers.source(QString{}) == nullptr);
  CHECK(&layers.source<Usgs>() == layers.source(QStringLiteral("usgs")));
}

TEST_CASE("the gauges of a network are pending, there, or not to come",
          "[app][layers]") {
  StationLayers layers;
  int told = 0;
  QObject::connect(&layers, &StationLayers::gaugesChanged, &layers,
                   [&told] { ++told; });
  const auto coops = [&layers] {
    return std::get<mov::view::NetworkGauges<Coops>>(layers.gauges());
  };
  CHECK(std::holds_alternative<mov::view::Pending>(coops()));
  layers.set_unavailable<Coops>();
  CHECK(std::holds_alternative<mov::view::Unavailable>(coops()));
  CHECK(told == 1);
  CHECK(std::holds_alternative<mov::view::Pending>(
      std::get<mov::view::NetworkGauges<Usgs>>(layers.gauges())));

  // A refresh can bring it after all, and a failure takes nothing away.
  layers.install<Coops>(
      mov::test::app::layer_of<Coops>(mov::test::app::coops_stations()));
  CHECK(std::holds_alternative<mov::view::SharedGauges<Coops>>(coops()));
  CHECK(told == 2);
  layers.set_unavailable<Coops>();
  CHECK(std::holds_alternative<mov::view::SharedGauges<Coops>>(coops()));
}

TEST_CASE("installing null takes a layer away", "[app][layers]") {
  StationLayers layers;
  layers.set_count_box(gulf());
  layers.install<Coops>(coops_layer());
  REQUIRE(layers.counts<Coops>().has_value());
  int coops_installed = 0;
  QObject::connect(&layers.source<Coops>(),
                   &mov::app::LayerSource::geoJsonChanged, &layers,
                   [&] { ++coops_installed; });
  layers.install<Coops>(nullptr);
  CHECK(coops_installed == 1);
  CHECK(layers.layer<Coops>() == nullptr);
  CHECK(layers.source<Coops>().geoJson().isEmpty());
  CHECK(not layers.counts<Coops>().has_value());
}

TEST_CASE("counts per type in the view", "[app][layers]") {
  StationLayers layers;
  int coops_installed = 0;
  int ndbc_installed = 0;
  QObject::connect(&layers.source<Coops>(),
                   &mov::app::LayerSource::geoJsonChanged, &layers,
                   [&] { ++coops_installed; });
  QObject::connect(&layers.source<Ndbc>(),
                   &mov::app::LayerSource::geoJsonChanged, &layers,
                   [&] { ++ndbc_installed; });
  std::vector<DS> installed;
  QObject::connect(&layers, &StationLayers::installed, &layers,
                   [&](DS source) { installed.push_back(source); });
  const auto coops = coops_layer();
  layers.install<Coops>(coops);
  layers.install<Ndbc>(ndbc_layer());
  CHECK(coops_installed == 1);
  CHECK(ndbc_installed == 1);
  CHECK(installed == std::vector{DS::noaa_coops, DS::ndbc});
  CHECK(layers.layer<Coops>() == coops);
  CHECK(layers.source<Coops>().geoJson() == coops->geojson);
  CHECK(not layers.source<Coops>().geoJson().isEmpty());
  CHECK(layers.source<Usgs>().geoJson().isEmpty());
  // No view yet: no counts.
  CHECK(not layers.counts<Coops>().has_value());
  CHECK(not layers.drawn_in_view().has_value());
  int counts_changed = 0;
  QObject::connect(&layers, &StationLayers::countsChanged, &layers,
                   [&] { ++counts_changed; });

  layers.set_count_box(gulf());
  CHECK(counts_changed == 1);
  // CO-OPS's 2 and NDBC's 2; USGS's is unknown.
  CHECK(layers.drawn_in_view() == 4U);
  const mov::view::InViewCounts counts = known_counts<Coops>(layers);
  CHECK(counts.of(ST::coops_water_level) == 2);
  CHECK(counts.of(ST::coops_met) == 1);
  CHECK(counts.of(ST::coops_air_gap) == 0);
  CHECK(counts.of(ST::coops_predictions) == 1);
  CHECK(counts.drawn == 2);  // Panama City's predictions are not shown
  // USGS has no layer: still unknown.
  CHECK(not layers.counts<Usgs>().has_value());

  const NetworkTreeListModel& rows = *layers.network_tree();
  const auto in_view = [&](DS s, std::optional<ST> t = std::nullopt) {
    return cell(rows, row_of(s, t), NetworkTreeListModel::InViewRole);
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
  CHECK(cell(rows, row_of(DS::usgs), NetworkTreeListModel::CountKnownRole) ==
        false);
  CHECK(cell(rows, row_of(DS::ndbc), NetworkTreeListModel::CountKnownRole) ==
        true);

  // New York only.
  layers.set_count_box(degrees(-75, -73, 41, 40));
  CHECK(in_view(DS::noaa_coops) == 1);
  CHECK(in_view(DS::noaa_coops, ST::coops_air_gap) == 1);
  CHECK(in_view(DS::ndbc) == 0);
}

TEST_CASE("a switch shows and hides types, and the counts follow",
          "[app][layers]") {
  StationLayers layers;
  layers.install<Coops>(coops_layer());
  layers.set_count_box(gulf());
  int shown_changes = 0;
  QObject::connect(&layers, &StationLayers::shownChanged, &layers,
                   [&] { ++shown_changes; });
  NetworkTreeListModel& rows = *layers.network_tree();
  const ChangeLog log{rows};

  // The user switches the predictions on.
  rows.clickEye(row_of(DS::noaa_coops, ST::coops_predictions));
  CHECK(shown_changes == 1);
  CHECK(layers.shown().contains(ST::coops_predictions));
  CHECK(layers.shownTypes() ==
        QStringList{"noaa_coops.water_level", "noaa_coops.met",
                    "noaa_coops.air_gap", "noaa_coops.predictions",
                    "usgs.stream", "ndbc.buoy", "ndbc.fixed"});
  CHECK(known_counts<Coops>(layers).drawn == 3);
  // Only what changed: the predictions' switch, and CO-OPS's eye and count,
  // each with what a screen reader hears. The type counts did not change.
  REQUIRE(log.changes.size() == 2);
  CHECK(log.changes[0].row == row_of(DS::noaa_coops));
  CHECK(log.changes[0].roles == QList<int>{NetworkTreeListModel::CoverageRole,
                                           NetworkTreeListModel::SpokenRole,
                                           NetworkTreeListModel::InViewRole});
  CHECK(log.changes[1].row == row_of(DS::noaa_coops, ST::coops_predictions));
  CHECK(log.changes[1].roles == QList<int>{NetworkTreeListModel::CoverageRole,
                                           NetworkTreeListModel::SpokenRole});

  // The same again changes nothing.
  layers.set_shown(layers.shown());
  CHECK(shown_changes == 1);
  CHECK(log.changes.size() == 2);

  // CO-OPS's eye: it draws, so all its types go off.
  rows.clickEye(row_of(DS::noaa_coops));
  CHECK(shown_changes == 2);
  CHECK((layers.shown() & mov::test::types_of(DS::noaa_coops)).empty());
  CHECK(known_counts<Coops>(layers).drawn == 0);
  CHECK(known_counts<Coops>(layers).of(ST::coops_water_level) == 2);
  CHECK(coverage(rows, row_of(DS::noaa_coops)) ==
        NetworkTreeListModel::Coverage::Hidden);

  // Not a row: ignored.
  rows.clickEye(-1);
  rows.clickEye(10);
  CHECK(shown_changes == 2);
}

TEST_CASE("a recount emits only the rows whose count changed",
          "[app][layers]") {
  StationLayers layers;
  layers.install<Coops>(coops_layer());
  layers.install<Ndbc>(ndbc_layer());
  layers.set_count_box(gulf());
  const ChangeLog log{*layers.network_tree()};
  // A view east of Pensacola: Dauphin Island and the NDBC buoy leave it;
  // Pensacola, Panama City and SGOF1 stay.
  layers.set_count_box(degrees(-88, -84, 31, 29));
  std::vector<int> changed_rows;
  for (const auto& c : log.changes) {
    CHECK(c.roles == QList<int>{NetworkTreeListModel::InViewRole});
    changed_rows.push_back(c.row);
  }
  CHECK(changed_rows ==
        std::vector{row_of(DS::noaa_coops),
                    row_of(DS::noaa_coops, ST::coops_water_level),
                    row_of(DS::ndbc), row_of(DS::ndbc, ST::ndbc_buoy)});
  // The same view again: nothing.
  const std::size_t before = log.changes.size();
  layers.set_count_box(degrees(-88, -84, 31, 29));
  CHECK(log.changes.size() == before);
}

TEST_CASE("a station is placed when an installed catalog has it",
          "[app][layers]") {
  StationLayers layers;
  const mov::app::ProjectLayerListModel no_projects;
  const auto placed = [&](const mov::view::StationRef& r) {
    return mov::app::facts_of(layers, no_projects, r).at.has_value();
  };
  CHECK(not placed(ref<Coops>("8729840")));
  layers.install<Coops>(coops_layer());
  CHECK(placed(ref<Coops>("8729840")));
  CHECK(not placed(ref<Coops>("8000000")));
  CHECK(not placed(ref<Ndbc>("42040")));
  CHECK(not placed(mov::view::ProjectStationRef{.layer = mov::view::LayerId{1},
                                                .station = 0}));
}

TEST_CASE("the camera's settled view reaches the counts", "[app][layers]") {
  // AppState wires MapCamera::settled to StationLayers (§4.1).
  mov::test::app::AppStateRig rig{mov::test::app::active_stations};
  mov::app::AppState& state = *rig.state;
  StationLayers& layers = *state.stationLayers();
  layers.install<Coops>(coops_layer());
  const mov::app::ViewBox box{
      .north_west = mov::app::GeoPoint{.lat = 31, .lon = -90},
      .south_east = mov::app::GeoPoint{.lat = 29, .lon = -84},
      .width_px = 600,
      .height_px = 300};
  state.mapCamera()->setView(box);
  CHECK(not layers.counts<Coops>().has_value());
  rig.time.advance(mov::app::MapCamera::settle_delay);
  REQUIRE(layers.counts<Coops>().has_value());
  CHECK(known_counts<Coops>(layers).drawn == 2);
}

TEST_CASE("the Data panel's open groups are the user's settings",
          "[app][layers]") {
  mov::test::app::AppStateRig rig{mov::test::app::active_stations};
  mov::app::AppState& state = *rig.state;
  NetworkTreeListModel& rows = *state.stationLayers()->network_tree();
  const int ndbc = row_of(DS::ndbc);
  rows.setExpanded(ndbc, false);
  CHECK(rig.settings.current().remembered.network_groups ==
        mov::view::GroupStates{{"network:ndbc", false}});
  CHECK(cell(rows, ndbc, NetworkTreeListModel::ExpandedRole) == false);
  // A change of the settings reaches the rows.
  rig.settings.update([](mov::view::UserSettings& s) {
    s.remembered.network_groups = {{"network:ndbc", true}};
  });
  CHECK(cell(rows, ndbc, NetworkTreeListModel::ExpandedRole) == true);
}

TEST_CASE("the types show as they were saved, a new one by its default",
          "[app][layers]") {
  StationLayers layers;
  layers.show_saved({{"ndbc.fixed", false}, {"noaa_coops.predictions", true}});
  CHECK(layers.shown() == ((mov::view::default_shown_types |
                            core::TypeSet{ST::coops_predictions}) -
                           core::TypeSet{ST::ndbc_fixed}));
}

// Decision 122: which types are on stays with the user.
TEST_CASE("the shown types are the user's, remembered", "[app][layers]") {
  mov::test::app::AppStateRig rig{mov::test::app::active_stations};
  // A first run: the defaults, saved at once.
  CHECK(rig.state->stationLayers()->shown() == mov::view::default_shown_types);
  const mov::view::TypeStates first =
      rig.settings.current().remembered.network_types;
  CHECK(first.size() == mov::core::app_station_types.size());
  CHECK(first.at("ndbc.fixed"));
  CHECK_FALSE(first.at("noaa_coops.predictions"));

  // A switch is saved, and a token this version does not know stays.
  rig.settings.update([](mov::view::UserSettings& s) {
    s.remembered.network_types.emplace("uk-ea.tide", false);
  });
  rig.state->stationLayers()->network_tree()->clickEye(
      row_of(DS::ndbc, ST::ndbc_fixed));
  const mov::view::TypeStates& now =
      rig.settings.current().remembered.network_types;
  CHECK_FALSE(now.at("ndbc.fixed"));
  CHECK(now.at("ndbc.buoy"));
  CHECK_FALSE(now.at("uk-ea.tide"));
}

TEST_CASE("CO-OPS' eye leaves the predictions off", "[app][layers]") {
  StationLayers layers;
  NetworkTreeListModel& rows = *layers.network_tree();
  rows.clickEye(row_of(DS::noaa_coops));
  CHECK((layers.shown() & mov::test::types_of(DS::noaa_coops)).empty());
  rows.clickEye(row_of(DS::noaa_coops));
  CHECK(layers.shown() == mov::view::default_shown_types);
}
