// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Station search, favorites and recents (docs/gui-design.md §4.8): the
// ranking through the app's folding and the map center, the provider
// filter, choosing a row (select and fly), the favorites' toggle and cap,
// an unresolved entry kept and written back as the user left it, and the
// recents' order and cap.

#include <QAbstractItemModel>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "map_pointer_rig.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/map_marks.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/saved_stations.hpp"
#include "mov/app/search_fold.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_search.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/must.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/saved_station.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"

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
namespace core = mov::core;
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
  mov::app::SettingsStore settings;
  mov::app::DisplaySetting display{settings, zones, map.time};
  mov::app::NotificationListModel notifications{map.time};
  mov::app::Favorites favorites{settings, map.selection, notifications};
  mov::app::Recents recents{settings, map.selection};
  StationSearch search{
      mov::app::StationSearchServices{.stations = {.catalogs = map.layers,
                                                   .projects = map.projects,
                                                   .answers = &map.saved},
                                      .selection = map.selection,
                                      .compared = map.compared,
                                      .camera = map.camera,
                                      .display = display,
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
  CHECK(rig.names(Section::Results) ==
        std::vector<QString>{QStringLiteral("Panama City"),
                             QStringLiteral("Pensacola")});
  CHECK(rig.search.rows()->rows()[0].detail == QStringLiteral("NOAA CO-OPS"));

  // Centred on Pensacola: it comes first, and each line says where.
  rig.settle_map();
  rig.search.setText(QStringLiteral("872"));
  CHECK(rig.names(Section::Results) ==
        std::vector<QString>{QStringLiteral("Pensacola"),
                             QStringLiteral("Panama City")});
  const auto& rows = rig.search.rows()->rows();
  CHECK(rows[0].detail == QStringLiteral("NOAA CO-OPS · at map center"));
  CHECK(rows[1].detail ==
        QStringLiteral("NOAA CO-OPS · 151 km E of map center"));
  CHECK(rows[1].id == QStringLiteral("8729108"));
  CHECK(rows[1].source == QStringLiteral("noaa_coops"));
  CHECK(rows[1].resolved);

  // The exact id over the name's words.
  rig.search.setText(QStringLiteral("PNSB1"));
  CHECK(rig.names(Section::Results) ==
        std::vector<QString>{QStringLiteral("Pensacola buoy")});
  // Folded and trimmed: case and marks do not matter.
  rig.search.setText(QStringLiteral("  PÉNSACOLA "));
  CHECK(rig.names(Section::Results) ==
        std::vector<QString>{QStringLiteral("Pensacola"),
                             QStringLiteral("Pensacola buoy")});
  // A word prefix ("City") over substrings, which go nearest first.
  rig.search.setText(QStringLiteral("c"));
  CHECK(rig.names(Section::Results) ==
        std::vector<QString>{QStringLiteral("Panama City"),
                             QStringLiteral("Pensacola"),
                             QStringLiteral("Pensacola buoy")});
  rig.search.setText(QString{});
  CHECK(rig.search.resultCount() == 0);
}

TEST_CASE("the source filter limits the results", "[app][search]") {
  SearchRig rig;
  CHECK(StationSearch::scopeNames() ==
        QStringList{QStringLiteral("All"), QStringLiteral("NOAA CO-OPS"),
                    QStringLiteral("USGS"), QStringLiteral("NDBC"),
                    QStringLiteral("Projects")});
  rig.search.setText(QStringLiteral("pensacola"));
  CHECK(rig.search.resultCount() == 2);
  int changes = 0;
  QObject::connect(&rig.search, &StationSearch::scopeIndexChanged, &rig.search,
                   [&] { ++changes; });
  rig.search.setScopeIndex(3);
  CHECK(changes == 1);
  CHECK(rig.names(Section::Results) ==
        std::vector<QString>{QStringLiteral("Pensacola buoy")});
  rig.search.setScopeIndex(2);  // USGS: no layer installed
  CHECK(rig.search.resultCount() == 0);
  rig.search.setScopeIndex(5);
  rig.search.setScopeIndex(-1);
  rig.search.setScopeIndex(2);
  CHECK(changes == 2);
  CHECK(rig.search.scopeIndex() == 2);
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
  // The chosen station is now the first recent (the empty field's list).
  rig.search.setText(QString{});
  CHECK(rig.names(Section::Recents) ==
        std::vector<QString>{QStringLiteral("Dauphin Island")});
  // Chosen again (a recent): flown to again.
  rig.search.choose(rig.first_of(Section::Recents));
  CHECK(flights.size() == 2);
  // Not rows: ignored.
  rig.search.choose(-1);
  rig.search.choose(99);
  rig.search.toggleFavorite(99);
  CHECK(flights.size() == 2);
  CHECK(rig.settings.current().remembered.favorites.empty());
}

TEST_CASE("a station chosen again goes to the front of the recents",
          "[app][search][recents]") {
  SearchRig rig;
  rig.search.setText(QStringLiteral("pensacola"));
  rig.search.choose(0);
  REQUIRE(rig.map.selection.current() == ref<Coops>("8729840"));
  // The list as another selection left it: Pensacola, still selected, is
  // second.
  rig.settings.update([](view::UserSettings& settings) {
    settings.remembered.recents = {saved("noaa_coops:8735180"),
                                   saved("noaa_coops:8729840")};
  });
  // Chosen again: the selection does not change, the recents do.
  rig.search.choose(0);
  CHECK(rig.settings.current().remembered.recents ==
        std::vector{saved("noaa_coops:8729840"), saved("noaa_coops:8735180")});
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
  CHECK(rig.names(Section::Favorites) ==
        std::vector<QString>{QStringLiteral("Panama City")});
  CHECK(rig.names(Section::Results).empty());  // listed once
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
  CHECK(rows[0].section == Section::Favorites);
  CHECK(rows[0].name == QStringLiteral("42040"));
  CHECK_FALSE(rows[0].resolved);
  CHECK(rows[0].detail == QStringLiteral("Not in the current station list"));
  CHECK(rows[1].resolved);
  // A favorite or recent the catalog has: no line under its name.
  CHECK(rows[1].detail.isEmpty());
  CHECK(rows[2].section == Section::Recents);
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

TEST_CASE("a favorite that only the open session has is named as there",
          "[app][search][favorites][saved_answers]") {
  SearchRig rig{with_lists({saved("ndbc:42040")})};
  const core::TimeRange at =
      *core::TimeRange::make(core::Time{}, core::Time{1h});
  auto name = core::StationText::make("As it was saved");
  REQUIRE(name.has_value());
  auto made = view::SavedAnswer::make(
      {.range = core::Between{.range = at},
       .choice =
           view::NdbcChoice{
               .station =
                   std::get<view::CatalogRef<Ndbc>>(ref<Ndbc>("42040")).id,
               .column = std::nullopt},
       .at = at,
       .fetched = core::Time{},
       .name = *std::move(name),
       .location = *core::Location::make({.lat = 29.2, .lon = -88.2}),
       .inputs = {}});
  REQUIRE(made.has_value());
  REQUIRE_FALSE(rig.search.rows()->rows()[0].resolved);
  rig.map.saved.replace(
      {std::make_shared<const view::SavedAnswer>(*std::move(made))});
  CHECK(rig.search.rows()->rows()[0].name == QStringLiteral("As it was saved"));
  CHECK(rig.search.rows()->rows()[0].resolved);
  rig.map.saved.replace({});
  CHECK(rig.search.rows()->rows()[0].name == QStringLiteral("42040"));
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
  const std::vector<QString> names = rig.names(Section::Recents);
  REQUIRE(names.size() == view::recents_cap);
  CHECK(names.front() == QStringLiteral("1000005"));
}

TEST_CASE("favorites first and filtered, then results, recents when empty",
          "[app][search]") {
  SearchRig rig{
      with_lists({saved("noaa_coops:8735180"), saved("ndbc:42040"),
                  saved("noaa_coops:8729840")},
                 {saved("noaa_coops:8729108"), saved("noaa_coops:8729840")})};
  // An empty field: every favorite in the user's order (42040 in no
  // catalog), then the recents.
  CHECK(rig.names(Section::Favorites) ==
        std::vector<QString>{QStringLiteral("Dauphin Island"),
                             QStringLiteral("42040"),
                             QStringLiteral("Pensacola")});
  CHECK(rig.names(Section::Results).empty());
  CHECK(rig.names(Section::Recents) ==
        std::vector<QString>{QStringLiteral("Panama City"),
                             QStringLiteral("Pensacola")});
  CHECK(rig.search.resultCount() == 0);
  const auto sections = [&] {
    std::vector<Section> out;
    for (const StationRow& row : rig.search.rows()->rows()) {
      out.push_back(row.section);
    }
    return out;
  };
  CHECK(std::ranges::is_sorted(sections()));

  const mov::app::StationListModel& model = *rig.search.rows();
  bool reset = false;
  QObject::connect(&model, &QAbstractItemModel::modelReset, &model,
                   [&] { reset = true; });
  rig.settle_map();
  // Text: the favorites that match, ranked (nearest the center first),
  // then the other matches, each once; no recents.
  rig.search.setText(QStringLiteral("a"));
  CHECK(rig.names(Section::Favorites) ==
        std::vector<QString>{QStringLiteral("Pensacola"),
                             QStringLiteral("Dauphin Island")});
  // "Air gap" by a word's prefix, then the substrings nearest first.
  CHECK(rig.names(Section::Results) ==
        std::vector<QString>{QStringLiteral("Air gap"),
                             QStringLiteral("Pensacola buoy"),
                             QStringLiteral("Panama City")});
  CHECK(rig.names(Section::Recents).empty());
  CHECK(rig.search.resultCount() == 5);
  CHECK(std::ranges::is_sorted(sections()));
  // A matched favorite has a match's line; every row its star.
  CHECK(model.rows()[0].detail ==
        QStringLiteral("NOAA CO-OPS · at map center"));
  CHECK(model.rows()[0].favorite);
  CHECK_FALSE(model.rows()[2].favorite);
  // No favorite matches: only results.
  rig.search.setText(QStringLiteral("panama"));
  CHECK(rig.names(Section::Favorites).empty());
  CHECK(rig.names(Section::Results) ==
        std::vector<QString>{QStringLiteral("Panama City")});
  // The source filter limits the favorites too.
  rig.search.setText(QStringLiteral("pensacola"));
  rig.search.setScopeIndex(3);  // NDBC
  CHECK(rig.names(Section::Favorites).empty());
  CHECK(rig.names(Section::Results) ==
        std::vector<QString>{QStringLiteral("Pensacola buoy")});
  rig.search.setScopeIndex(0);
  CHECK(rig.names(Section::Favorites) ==
        std::vector<QString>{QStringLiteral("Pensacola")});
  // Empty again: the saved lists.
  rig.search.setText(QStringLiteral("  "));
  CHECK(rig.names(Section::Favorites).size() == 3);
  CHECK(rig.names(Section::Recents).size() == 2);
  CHECK_FALSE(reset);
}

TEST_CASE("a toggled star moves the row; the keys' row follows its station",
          "[app][search][favorites]") {
  SearchRig rig;
  rig.search.setText(QStringLiteral("872"));
  REQUIRE(rig.names(Section::Results) ==
          std::vector<QString>{QStringLiteral("Panama City"),
                               QStringLiteral("Pensacola")});
  const auto name_at = [&](int row) {
    return rig.search.rows()->rows()[static_cast<std::size_t>(row)].name;
  };
  // Pensacola's star, the keys on Panama City: Pensacola moves first,
  // Panama City to the second row, and the keys with it.
  CHECK(rig.search.toggleFavorite(1, 0) == 1);
  CHECK(name_at(0) == QStringLiteral("Pensacola"));
  CHECK(rig.search.rows()->rows()[0].section == Section::Favorites);
  CHECK(name_at(1) == QStringLiteral("Panama City"));
  // The keys' own row: it follows the station into Favorites.
  CHECK(rig.search.toggleFavorite(1, 1) == 0);
  CHECK(name_at(0) == QStringLiteral("Panama City"));
  CHECK(rig.names(Section::Results).empty());
  // Out again, from a recent's row with an empty field: the station stays
  // among the recents, and so do the keys.
  rig.map.selection.select(ref<Coops>("8729840"));
  rig.search.setText(QString{});
  REQUIRE(rig.names(Section::Favorites) ==
          std::vector<QString>{QStringLiteral("Pensacola"),
                               QStringLiteral("Panama City")});
  const int recent = rig.first_of(Section::Recents);
  CHECK(rig.search.toggleFavorite(recent, recent) == 1);
  CHECK(name_at(1) == QStringLiteral("Pensacola"));
  CHECK(rig.search.rows()->rows()[1].section == Section::Recents);
  CHECK_FALSE(rig.search.rows()->rows()[1].favorite);
  // A station that leaves the list: the row at its index; none, -1.
  CHECK(rig.search.toggleFavorite(0, 0) == 0);
  CHECK(rig.search.toggleFavorite(0, -1) == -1);
  CHECK(rig.search.toggleFavorite(99, 3) == 3);
}

TEST_CASE("the list's roles for QML", "[app][search]") {
  SearchRig rig{with_lists({saved("noaa_coops:8729840")})};
  rig.search.setText(QStringLiteral("dauphin"));
  const mov::app::StationListModel& model = *rig.search.rows();
  CHECK(model.rowCount(QModelIndex{}) == 1);
  CHECK(model.rowCount(model.index(0)) == 0);
  const auto role = [&](int row, int r) {
    return model.data(model.index(row), r);
  };
  using Model = mov::app::StationListModel;
  CHECK(role(0, Model::SectionRole) ==
        QVariant{static_cast<int>(Model::Section::Results)});
  CHECK(role(0, Model::SectionTitleRole) ==
        QVariant{QStringLiteral("Stations")});
  CHECK(role(0, Model::NameRole) == QVariant{QStringLiteral("Dauphin Island")});
  CHECK(role(0, Model::IdRole) == QVariant{QStringLiteral("8735180")});
  CHECK(role(0, Model::SourceRole) == QVariant{QStringLiteral("noaa_coops")});
  CHECK(role(0, Model::DetailRole) == QVariant{QStringLiteral("NOAA CO-OPS")});
  CHECK(role(0, Model::ResolvedRole) == QVariant{true});
  CHECK(role(0, Model::FavoriteRole) == QVariant{false});
  CHECK_FALSE(role(0, Qt::DisplayRole).isValid());
  CHECK_FALSE(model.data(model.index(5), Model::NameRole).isValid());
  CHECK(model.roleNames().value(Model::IdRole) == "stationId");
  // The empty field: the favorite (no line), then the recent.
  rig.map.selection.select(ref<Coops>("8735180"));
  rig.search.setText(QString{});
  REQUIRE(model.rowCount(QModelIndex{}) == 2);
  CHECK(role(0, Model::SectionRole) ==
        QVariant{static_cast<int>(Model::Section::Favorites)});
  CHECK(role(0, Model::SectionTitleRole) ==
        QVariant{QStringLiteral("Favorites")});
  CHECK(role(0, Model::DetailRole) == QVariant{QString{}});
  CHECK(role(0, Model::FavoriteRole) == QVariant{true});
  CHECK(role(1, Model::SectionRole) ==
        QVariant{static_cast<int>(Model::Section::Recents)});
  CHECK(role(1, Model::SectionTitleRole) == QVariant{QStringLiteral("Recent")});
}

TEST_CASE("project stations are found under All and Projects",
          "[app][search]") {
  SearchRig rig;
  mov::test::app::add_project(rig.map.projects, "io/imeds/msl_small.imeds",
                              QStringLiteral("gauges.imeds"));
  rig.search.setText(QStringLiteral("8413320"));
  REQUIRE(rig.names(Section::Results) ==
          std::vector<QString>{QStringLiteral("NOAA_8413320")});
  const StationRow& row = rig.search.rows()->rows()[0];
  CHECK(row.source == QStringLiteral("project"));
  CHECK(row.detail.contains(QStringLiteral("gauges.imeds")));
  CHECK(std::holds_alternative<view::ProjectStationRef>(row.ref));

  const auto scope = [](const char* name) {
    return static_cast<int>(
        StationSearch::scopeNames().indexOf(QString::fromLatin1(name)));
  };
  rig.search.setScopeIndex(scope("Projects"));
  CHECK(rig.search.resultCount() == 1);
  rig.search.setScopeIndex(scope("NDBC"));
  CHECK(rig.search.resultCount() == 0);

  // Projects shows only the projects: not the catalogs' Pensacola.
  rig.search.setScopeIndex(scope("All"));
  rig.search.setText(QStringLiteral("pensacola"));
  CHECK(rig.search.resultCount() == 2);
  rig.search.setScopeIndex(scope("Projects"));
  CHECK(rig.search.resultCount() == 0);

  // A removed layer's stations leave the results.
  rig.search.setText(QStringLiteral("8413320"));
  REQUIRE(rig.search.resultCount() == 1);
  rig.map.projects.remove(0);
  CHECK(rig.search.resultCount() == 0);
}

TEST_CASE("adding a row to compare leaves the selection and the list",
          "[app][search]") {
  SearchRig rig;
  rig.search.setText(QStringLiteral("dauphin"));
  const auto rows = rig.search.rows()->rows();
  rig.search.addToCompare(0);
  CHECK(rig.map.compared.slot_of(ref<Coops>("8735180")).has_value());
  CHECK_FALSE(rig.map.selection.active());
  CHECK(rig.search.rows()->rows() == rows);
  // Again it is refused, as CompareSet::add says: it is not taken out.
  rig.search.addToCompare(0);
  CHECK(rig.map.compared.slot_of(ref<Coops>("8735180")).has_value());
  rig.search.addToCompare(-1);
  rig.search.addToCompare(99);
}
