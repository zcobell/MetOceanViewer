// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Station search, favorites and recents (docs/gui-design.md §4.8): the
// ranking through the app's folding and the map center, the provider
// filter, choosing a row (select and fly), the favorites' toggle and cap,
// an unresolved entry kept and written back as the user left it, and the
// recents' order and cap.

#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "map_pointer_rig.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/map_marks.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/saved_stations.hpp"
#include "mov/app/search_fold.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_search.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/must.hpp"
#include "mov/view/saved_station.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::StationRow;
using mov::app::StationSearch;
using mov::test::app::catalog_of;
using mov::test::app::catalog_text;
using mov::test::app::Coops;
using mov::test::app::layer_of;
using mov::test::app::Ndbc;
using mov::test::app::PointerRig;
using mov::test::app::ref;
namespace view = mov::view;

view::SavedStation saved(std::string_view text) {
  return mov::test::must(view::parse_saved_station(text));
}

view::UserSettings with_lists(std::vector<view::SavedStation> favorites,
                              std::vector<view::SavedStation> recents = {}) {
  view::UserSettings settings;
  settings.remembered.favorites = std::move(favorites);
  settings.remembered.recents = std::move(recents);
  return settings;
}

/// The map's objects (four CO-OPS stations and the Pensacola buoy), with
/// search, favorites and recents over them as AppState wires them.
struct SearchRig {
  explicit SearchRig(const view::UserSettings& initial = {})
      : settings{initial} {}

  /// Settles the camera on the Gulf view, centred on Pensacola.
  void settle_map() {
    map.show();
    map.time.advance(1s);
  }

  [[nodiscard]] std::vector<QString> names(StationRow::Section section) {
    std::vector<QString> out;
    for (const StationRow& row : search.rows()->rows()) {
      if (row.section == section) {
        out.push_back(row.name);
      }
    }
    return out;
  }

  /// The first row of `section`.
  [[nodiscard]] int first_of(StationRow::Section section) {
    const auto& rows = search.rows()->rows();
    for (std::size_t i = 0; i < rows.size(); ++i) {
      if (rows[i].section == section) {
        return static_cast<int>(i);
      }
    }
    FAIL("no row in the section");
    return -1;
  }

  PointerRig map;
  mov::test::FakeZones zones{{"UTC"}};
  mov::app::Query query{map.selection, map.layers, map.time, zones, {}};
  mov::app::SettingsStore settings;
  mov::app::NotificationListModel notifications{map.time};
  mov::app::Favorites favorites{settings, map.selection, notifications};
  mov::app::Recents recents{settings, map.selection};
  StationSearch search{
      mov::app::StationSearchServices{.layers = map.layers,
                                      .selection = map.selection,
                                      .camera = map.camera,
                                      .query = query,
                                      .settings = settings,
                                      .favorites = favorites}};
};

using Section = StationRow::Section;

}  // namespace

TEST_CASE("search folds case, marks and compatibility forms", "[app][search]") {
  CHECK(mov::app::fold_for_search(QStringLiteral("Île-de-France")) ==
        "ile-de-france");
  CHECK(mov::app::fold_for_search(QStringLiteral("STRASSE")) == "strasse");
  CHECK(mov::app::fold_for_search(QStringLiteral("ﬁsh")) == "fish");
  CHECK(mov::app::fold_for_search(QStringLiteral("Ångström")) == "angstrom");
  CHECK(mov::app::fold_for_search(QString{}).empty());
}

TEST_CASE("results rank by match, then nearest the map center",
          "[app][search]") {
  SearchRig rig;
  // Two id prefixes: without a settled map, by id.
  rig.search.setText(QStringLiteral("8729"));
  CHECK(rig.search.resultCount() == 2);
  CHECK(rig.names(Section::results) ==
        std::vector<QString>{QStringLiteral("Panama City"),
                             QStringLiteral("Pensacola")});
  CHECK(rig.search.rows()->rows()[0].detail == QStringLiteral("NOAA CO-OPS"));

  // Centred on Pensacola: it comes first, and each line says where.
  rig.settle_map();
  rig.search.setText(QStringLiteral("872"));
  CHECK(rig.names(Section::results) ==
        std::vector<QString>{QStringLiteral("Pensacola"),
                             QStringLiteral("Panama City")});
  const auto& rows = rig.search.rows()->rows();
  CHECK(rows[0].detail == QStringLiteral("NOAA CO-OPS · at map center"));
  CHECK(rows[1].detail ==
        QStringLiteral("NOAA CO-OPS · 151 km E of map center"));
  CHECK(rows[1].id == QStringLiteral("8729108"));
  CHECK(rows[1].provider == QStringLiteral("noaa_coops"));
  CHECK(rows[1].resolved);

  // The exact id over the name's words.
  rig.search.setText(QStringLiteral("PNSB1"));
  CHECK(rig.names(Section::results) ==
        std::vector<QString>{QStringLiteral("Pensacola buoy")});
  // Folded and trimmed: case and marks do not matter.
  rig.search.setText(QStringLiteral("  PÉNSACOLA "));
  CHECK(rig.names(Section::results) ==
        std::vector<QString>{QStringLiteral("Pensacola"),
                             QStringLiteral("Pensacola buoy")});
  // A word prefix ("City") over substrings, which go nearest first.
  rig.search.setText(QStringLiteral("c"));
  CHECK(rig.names(Section::results) ==
        std::vector<QString>{QStringLiteral("Panama City"),
                             QStringLiteral("Pensacola"),
                             QStringLiteral("Pensacola buoy")});
  rig.search.setText(QString{});
  CHECK(rig.search.resultCount() == 0);
}

TEST_CASE("the provider filter limits the results", "[app][search]") {
  SearchRig rig;
  CHECK(StationSearch::providerNames() ==
        QStringList{QStringLiteral("All providers"),
                    QStringLiteral("NOAA CO-OPS"), QStringLiteral("USGS"),
                    QStringLiteral("NDBC")});
  rig.search.setText(QStringLiteral("pensacola"));
  CHECK(rig.search.resultCount() == 2);
  int changes = 0;
  QObject::connect(&rig.search, &StationSearch::providerIndexChanged,
                   &rig.search, [&] { ++changes; });
  rig.search.setProviderIndex(3);
  CHECK(changes == 1);
  CHECK(rig.names(Section::results) ==
        std::vector<QString>{QStringLiteral("Pensacola buoy")});
  rig.search.setProviderIndex(2);  // USGS: no layer installed
  CHECK(rig.search.resultCount() == 0);
  rig.search.setProviderIndex(4);
  rig.search.setProviderIndex(-1);
  rig.search.setProviderIndex(2);
  CHECK(changes == 2);
  CHECK(rig.search.providerIndex() == 2);
}

TEST_CASE("choosing a row selects the station and flies to it",
          "[app][search]") {
  SearchRig rig;
  std::vector<mov::app::GeoPoint> flights;
  QObject::connect(
      &rig.map.marks, &mov::app::MapMarks::flyRequested, &rig.map.marks,
      [&](const mov::app::GeoPoint& to) { flights.push_back(to); });
  rig.search.setText(QStringLiteral("dauphin"));
  rig.search.choose(0);
  CHECK(rig.map.selection.current() == ref<Coops>("8735180"));
  CHECK(flights.size() == 1);
  // The chosen station is now the first recent.
  CHECK(rig.names(Section::recents) ==
        std::vector<QString>{QStringLiteral("Dauphin Island")});
  // Chosen again (a recent): flown to again.
  rig.search.choose(rig.first_of(Section::recents));
  CHECK(flights.size() == 2);
  // Not rows: ignored.
  rig.search.choose(-1);
  rig.search.choose(99);
  rig.search.toggleFavorite(99);
  CHECK(flights.size() == 2);
  CHECK(rig.settings.current().remembered.favorites.empty());
}

TEST_CASE("a favorite is toggled from a row or from the selection",
          "[app][search][favorites]") {
  SearchRig rig;
  int star_changes = 0;
  QObject::connect(&rig.favorites, &mov::app::Favorites::selectedChanged,
                   &rig.favorites, [&] { ++star_changes; });
  CHECK_FALSE(rig.favorites.selectedCanBeFavorite());
  rig.favorites.toggleSelected();  // nothing selected
  CHECK(rig.settings.current().remembered.favorites.empty());

  rig.search.setText(QStringLiteral("panama"));
  rig.search.toggleFavorite(0);  // Ctrl Enter on the result
  CHECK(rig.settings.current().remembered.favorites ==
        std::vector{saved("noaa_coops:8729108")});
  CHECK(rig.search.rows()->rows()[0].favorite);
  CHECK(rig.names(Section::favorites) ==
        std::vector<QString>{QStringLiteral("Panama City")});
  CHECK(rig.search.rows()->data(rig.search.rows()->index(0),
                                mov::app::StationListModel::FavoriteRole) ==
        QVariant{true});

  // The Details star: the selected station.
  rig.map.selection.select(ref<Coops>("8729840"));
  CHECK(rig.favorites.selectedCanBeFavorite());
  CHECK_FALSE(rig.favorites.selectedIsFavorite());
  rig.favorites.toggleSelected();
  CHECK(rig.favorites.selectedIsFavorite());
  CHECK(rig.settings.current().remembered.favorites ==
        std::vector{saved("noaa_coops:8729108"), saved("noaa_coops:8729840")});
  rig.favorites.toggleSelected();
  CHECK_FALSE(rig.favorites.selectedIsFavorite());
  CHECK(star_changes > 0);

  // A project station is never a favorite.
  rig.map.selection.select(
      view::ProjectStationRef{.layer = view::LayerId{1}, .station = 0});
  CHECK_FALSE(rig.favorites.selectedCanBeFavorite());
  rig.favorites.toggleSelected();
  CHECK(rig.settings.current().remembered.favorites ==
        std::vector{saved("noaa_coops:8729108")});
}

TEST_CASE("favorites stop at 500, with a toast", "[app][search][favorites]") {
  std::vector<view::SavedStation> full;
  full.reserve(view::favorites_cap);
  for (std::size_t i = 0; i < view::favorites_cap; ++i) {
    full.push_back(saved("noaa_coops:" + std::to_string(1'000'000 + i)));
  }
  SearchRig rig{with_lists(full)};
  rig.map.selection.select(ref<Coops>("8729840"));
  rig.favorites.toggleSelected();
  CHECK(rig.settings.current().remembered.favorites == full);
  CHECK_FALSE(rig.favorites.selectedIsFavorite());
  REQUIRE(rig.notifications.rowCount(QModelIndex{}) == 1);
  CHECK(rig.notifications
            .data(rig.notifications.index(0),
                  mov::app::NotificationListModel::TitleRole)
            .toString() == QStringLiteral("Favorites are full"));
  // Removing one makes room.
  rig.map.selection.select(ref<Coops>("1000000"));
  rig.favorites.toggleSelected();
  rig.map.selection.select(ref<Coops>("8729840"));
  rig.favorites.toggleSelected();
  CHECK(rig.favorites.selectedIsFavorite());
  CHECK(rig.settings.current().remembered.favorites.size() ==
        view::favorites_cap);
}

TEST_CASE("an unresolved favorite is kept, shown dimmed, and written back",
          "[app][search][favorites]") {
  // 42040 is in no installed catalog.
  SearchRig rig{with_lists({saved("ndbc:42040"), saved("noaa_coops:8729840")},
                           {saved("ndbc:42040")})};
  const auto& rows = rig.search.rows()->rows();
  REQUIRE(rows.size() == 3);
  CHECK(rows[0].section == Section::favorites);
  CHECK(rows[0].name == QStringLiteral("42040"));
  CHECK_FALSE(rows[0].resolved);
  CHECK(rows[0].detail == QStringLiteral("Not in the current station list"));
  CHECK(rows[1].resolved);
  CHECK(rows[1].detail == QStringLiteral("NOAA CO-OPS"));
  CHECK(rows[2].section == Section::recents);
  CHECK_FALSE(rows[2].resolved);

  // Another favorite: the list is written as the user left it, the
  // unresolved entry in its place.
  rig.map.selection.select(ref<Coops>("8735180"));
  rig.favorites.toggleSelected();
  const std::vector expected{saved("ndbc:42040"), saved("noaa_coops:8729840"),
                             saved("noaa_coops:8735180")};
  CHECK(rig.settings.current().remembered.favorites == expected);
  CHECK(view::serialize_user_settings(rig.settings.current())
            .at("state/favorites") ==
        "ndbc:42040,noaa_coops:8729840,noaa_coops:8735180");

  // A refresh that has it resolves it.
  rig.map.layers.install<Ndbc>(layer_of<Ndbc>(catalog_of<Ndbc>(catalog_text(
      "ndbc",
      R"({"id":"42040","name":"Mobile South","lon":-88.237,"lat":29.207,"ndbc":{"platform_type":"buoy"}})"))));
  CHECK(rig.search.rows()->rows()[0].name == QStringLiteral("Mobile South"));
  CHECK(rig.search.rows()->rows()[0].resolved);
  CHECK(rig.settings.current().remembered.favorites == expected);
}

TEST_CASE("recents go most recent first, each once, at most 10",
          "[app][search][recents]") {
  SearchRig rig;
  for (int i = 0; i < 12; ++i) {
    rig.map.selection.select(ref<Coops>(std::to_string(1'000'000 + i)));
  }
  const auto& recents = rig.settings.current().remembered.recents;
  REQUIRE(recents.size() == view::recents_cap);
  CHECK(recents.front() == saved("noaa_coops:1000011"));
  CHECK(recents.back() == saved("noaa_coops:1000002"));
  rig.map.selection.select(ref<Coops>("1000005"));
  CHECK(recents.front() == saved("noaa_coops:1000005"));
  CHECK(recents[1] == saved("noaa_coops:1000011"));
  CHECK(recents.size() == view::recents_cap);
  // A cleared selection and a project station are not recorded.
  rig.map.selection.clear();
  rig.map.selection.select(
      view::ProjectStationRef{.layer = view::LayerId{1}, .station = 0});
  CHECK(recents.front() == saved("noaa_coops:1000005"));
  // The rows follow the list.
  const std::vector<QString> names = rig.names(Section::recents);
  REQUIRE(names.size() == view::recents_cap);
  CHECK(names.front() == QStringLiteral("1000005"));
}

TEST_CASE("the list's roles for QML", "[app][search]") {
  SearchRig rig{with_lists({saved("noaa_coops:8729840")})};
  rig.search.setText(QStringLiteral("dauphin"));
  const mov::app::StationListModel& model = *rig.search.rows();
  CHECK(model.rowCount(QModelIndex{}) == 2);
  CHECK(model.rowCount(model.index(0)) == 0);
  const auto role = [&](int row, int r) {
    return model.data(model.index(row), r);
  };
  using Model = mov::app::StationListModel;
  CHECK(role(0, Model::SectionRole) == QVariant{QStringLiteral("results")});
  CHECK(role(1, Model::SectionRole) == QVariant{QStringLiteral("favorites")});
  CHECK(role(0, Model::NameRole) == QVariant{QStringLiteral("Dauphin Island")});
  CHECK(role(0, Model::IdRole) == QVariant{QStringLiteral("8735180")});
  CHECK(role(0, Model::ProviderRole) == QVariant{QStringLiteral("noaa_coops")});
  CHECK(role(0, Model::DetailRole) == QVariant{QStringLiteral("NOAA CO-OPS")});
  CHECK(role(0, Model::ResolvedRole) == QVariant{true});
  CHECK(role(1, Model::FavoriteRole) == QVariant{true});
  CHECK_FALSE(role(0, Qt::DisplayRole).isValid());
  CHECK_FALSE(model.data(model.index(5), Model::NameRole).isValid());
  CHECK(model.roleNames().value(Model::IdRole) == "stationId");
  rig.map.selection.select(ref<Coops>("8735180"));
  CHECK(role(2, Model::SectionRole) == QVariant{QStringLiteral("recents")});
}
