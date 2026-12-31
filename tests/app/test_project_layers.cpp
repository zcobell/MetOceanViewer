// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The project layers (mov/app/project_layer_list_model.hpp; docs/gui-design.md
// §4.9, §5.2): a layer's Data row, its palette slot, show and hide, Zoom to,
// Remove, the map's one source; and the layer's stations where the catalogs'
// are: facts_of, pick, search and Details.

#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantMap>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "hwm_fixtures.hpp"
#include "map_pointer_rig.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/layer_color.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/project_payload.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::ProjectLayerListModel;
namespace core = mov::core;
namespace io = mov::io;
namespace view = mov::view;

using mov::test::app::add_project;

/// Adds `fixture` (an IMEDS file) to `projects` as a layer; its id.
view::LayerId add(ProjectLayerListModel& projects, std::string_view fixture,
                  QString name) {
  return add_project(projects, fixture, std::move(name));
}

/// Counts `signal`'s emissions.
template <class Signal>
[[nodiscard]] std::shared_ptr<int> count(const ProjectLayerListModel& model,
                                         Signal signal) {
  auto counter = std::make_shared<int>(0);
  QObject::connect(&model, signal, [counter] { ++*counter; });
  return counter;
}

[[nodiscard]] QVariant role(const ProjectLayerListModel& model, int row,
                            ProjectLayerListModel::Role r) {
  return model.data(model.index(row), r);
}

[[nodiscard]] mov::app::LayerColor color(const ProjectLayerListModel& model,
                                         int row) {
  return role(model, row, ProjectLayerListModel::Role::LayerColorRole)
      .value<mov::app::LayerColor>();
}

}  // namespace

TEST_CASE("a project layer's Data row", "[app][project_layers]") {
  ProjectLayerListModel projects;
  const auto changed = count(projects, &ProjectLayerListModel::layersChanged);
  const auto first = add(projects, "io/imeds/msl_small.imeds",
                         QStringLiteral("msl_small.imeds"));
  const auto second = add(projects, "io/imeds/mllw_small.imeds",
                          QStringLiteral("mllw_small.imeds"));
  CHECK(first != second);
  REQUIRE(projects.count() == 2);
  CHECK(*changed == 2);
  using R = ProjectLayerListModel::Role;
  CHECK(role(projects, 0, R::NameRole) == QStringLiteral("msl_small.imeds"));
  const QString detail = role(projects, 0, R::FactsRole).toString();
  CHECK(detail.startsWith(QStringLiteral("2 stations")));
  CHECK(detail.contains(QStringLiteral("2015")));
  // The next palette slot each.
  CHECK(color(projects, 0).slot() == 0);
  CHECK(color(projects, 1).slot() == 1);
  CHECK(role(projects, 0, R::ShownRole) == true);
  CHECK(role(projects, 0, R::CanZoomRole) == true);
  CHECK_FALSE(role(projects, 2, R::NameRole).isValid());
  CHECK(projects.roleNames().value(R::LayerColorRole) == "layerColor");
}

TEST_CASE("show, hide, Zoom to and Remove", "[app][project_layers]") {
  ProjectLayerListModel projects;
  const auto id = add(projects, "io/imeds/msl_small.imeds",
                      QStringLiteral("msl_small.imeds"));
  const auto changed = count(projects, &ProjectLayerListModel::layersChanged);
  std::vector<std::pair<mov::app::GeoPoint, mov::app::GeoPoint>> zoom;
  QObject::connect(&projects, &ProjectLayerListModel::zoomRequested,
                   [&zoom](mov::app::GeoPoint sw, mov::app::GeoPoint ne) {
                     zoom.emplace_back(sw, ne);
                   });
  std::vector<view::LayerId> removed;
  QObject::connect(
      &projects, &ProjectLayerListModel::removed,
      [&removed](view::LayerId layer) { removed.push_back(layer); });

  projects.setShown(0, false);
  CHECK_FALSE(projects.layers()[0].shown);
  CHECK(*changed == 1);
  projects.setShown(0, false);  // no change
  CHECK(*changed == 1);
  // The map's entry, by the keys the style reads (project_map_layer).
  const QVariantMap map_layer = projects.mapLayers().front().toMap();
  const auto key = [](std::string_view k) {
    return QString::fromLatin1(k.data(), static_cast<qsizetype>(k.size()));
  };
  CHECK(map_layer.size() == 3);
  CHECK(map_layer.value(key(view::project_map_layer::property)) ==
        QStringLiteral("layer_%1").arg(id.value()));
  CHECK(map_layer.value(key(view::project_map_layer::color))
            .value<mov::app::LayerColor>()
            .slot() == 0);
  CHECK(map_layer.value(key(view::project_map_layer::shown)) == false);

  projects.zoomTo(0);
  REQUIRE(zoom.size() == 1);
  const auto [sw, ne] = zoom.front();
  // The box of its stations: 39.355 N 74.4183 W to 44.3917 N 68.205 W.
  CHECK(sw.lat == 39.355);
  CHECK(sw.lon == -74.4183);
  CHECK(ne.lat == 44.3917);
  CHECK(ne.lon == -68.205);
  projects.zoomTo(3);  // no row
  CHECK(zoom.size() == 1);

  projects.remove(0);
  CHECK(projects.count() == 0);
  REQUIRE(removed.size() == 1);
  CHECK(removed.front() == id);
  CHECK(projects.find(id) == nullptr);
  projects.remove(0);  // no row
  CHECK(removed.size() == 1);
}

namespace {

/// The source of `projects`' layers as project_source writes it at once.
[[nodiscard]] QString expected_source(const ProjectLayerListModel& projects) {
  const auto layers = mov::core::to_vector(
      projects.layers() |
      // Marks have a source of their own.
      std::views::filter([](const mov::app::ProjectLayer& layer) {
        return stations_of(layer) != nullptr;
      }) |
      std::views::transform([&projects](const mov::app::ProjectLayer& layer) {
        return view::SourceLayer{
            .payload = &stations_of(layer)->data()->payload,
            .rings = projects.rings(layer.id)};
      }));
  return QString::fromStdString(view::project_source(layers));
}

}  // namespace

TEST_CASE("the map's source holds every layer's stations",
          "[app][project_layers]") {
  ProjectLayerListModel projects;
  const auto sources = count(projects, &ProjectLayerListModel::geoJsonChanged);
  const auto first =
      add(projects, "io/imeds/msl_small.imeds", QStringLiteral("a"));
  const auto second =
      add(projects, "io/imeds/mllw_small.imeds", QStringLiteral("b"));
  // Joined once for both adds (one per event loop turn), and the same
  // bytes as project_source of every layer.
  CHECK(*sources == 0);
  REQUIRE(mov::test::drive_until([&] { return *sources == 1; }, 5s));
  CHECK_FALSE(mov::test::drive_until([&] { return *sources > 1; }, 50ms));
  CHECK(projects.geoJson() == expected_source(projects));
  CHECK(projects.geoJson().contains(
      QStringLiteral("layer_%1").arg(first.value())));
  CHECK(projects.geoJson().contains(
      QStringLiteral("layer_%1").arg(second.value())));

  projects.remove(0);
  REQUIRE(mov::test::drive_until([&] { return *sources == 2; }, 5s));
  CHECK(projects.geoJson() == expected_source(projects));
  CHECK_FALSE(projects.geoJson().contains(
      QStringLiteral("layer_%1").arg(first.value())));

  // Showing or hiding changes the style, not the source.
  projects.setShown(0, false);
  CHECK_FALSE(mov::test::drive_until([&] { return *sources > 2; }, 50ms));
}

TEST_CASE("layers prepared elsewhere are as if they had been added",
          "[app][project_layers]") {
  ProjectLayerListModel added;
  add(added, "io/imeds/msl_small.imeds", QStringLiteral("a"));
  add(added, "io/imeds/msl_small.imeds", QStringLiteral("b"));
  mov::test::app::add_marks(added, QStringLiteral("marks.csv"),
                            mov::test::app::spread_marks());
  added.setShown(0, false);
  REQUIRE(mov::test::drive_until(
      [&] { return added.geoJson() == expected_source(added); }, 5s));

  ProjectLayerListModel other;
  // The two models count alike: this one is past the ids of the first.
  static_cast<void>(other.reserve_ids(10));
  const view::LayerId old =
      add(other, "io/imeds/mllw_small.imeds", QStringLiteral("old"));
  const auto resets = count(other, &ProjectLayerListModel::modelReset);
  const auto replaced = count(other, &ProjectLayerListModel::replaced);
  const auto sources = count(other, &ProjectLayerListModel::geoJsonChanged);
  const mov::app::PreparedLayers before =
      other.replace(mov::app::PreparedLayers{core::to_vector(added.layers())});
  REQUIRE(before.layers().size() == 1);
  CHECK(before.layers().front().id == old);
  CHECK(other.find(old) == nullptr);
  CHECK(other.count() == 3);
  CHECK(other.geoJson() == added.geoJson());
  CHECK(other.hwmGeoJson() == added.hwmGeoJson());
  CHECK(other.mapLayers() == added.mapLayers());
  CHECK(other.shownMarks() == added.shownMarks());
  CHECK(*resets == 1);
  CHECK(*replaced == 1);
  // The join that the add had asked for is not made any more.
  CHECK_FALSE(mov::test::drive_until([&] { return *sources > 1; }, 50ms));
}

TEST_CASE("ids reserved for later are nobody else's", "[app][project_layers]") {
  ProjectLayerListModel projects;
  const std::vector<view::LayerId> ids = projects.reserve_ids(3);
  REQUIRE(ids.size() == 3);
  const view::LayerId next =
      add(projects, "io/imeds/msl_small.imeds", QStringLiteral("a"));
  CHECK(ids[0] != ids[1]);
  CHECK(ids[1] != ids[2]);
  CHECK_FALSE(std::ranges::contains(ids, next));
}

TEST_CASE("many adds make one source, byte for byte", "[app][project_layers]") {
  ProjectLayerListModel projects;
  for (int i = 0; i < 20; ++i) {
    static_cast<void>(add(
        projects,
        i % 2 == 0 ? "io/imeds/msl_small.imeds" : "io/imeds/mllw_small.imeds",
        QStringLiteral("f%1").arg(i)));
  }
  REQUIRE(mov::test::drive_until(
      [&] { return projects.geoJson() == expected_source(projects); }, 5s));
}

TEST_CASE("a project station's facts come from its layer",
          "[app][project_layers]") {
  mov::test::app::PointerRig rig;
  const auto id = add(rig.projects, "io/imeds/msl_small.imeds",
                      QStringLiteral("msl_small.imeds"));
  const view::StationRef ref =
      view::ProjectStationRef{.layer = id, .station = 1};
  const mov::app::StationFacts facts =
      mov::app::facts_of(rig.layers, rig.projects, ref);
  CHECK(facts.name == QStringLiteral("NOAA_8413320"));
  CHECK(facts.from_project());
  CHECK(facts.token.toStdString() == mov::app::project_source_token);
  CHECK(facts.label == QStringLiteral("msl_small.imeds"));
  CHECK(facts.layer_color().slot() == 0);
  CHECK(std::get<mov::app::ProjectSource>(facts.source).color ==
        mov::app::LayerColor{mov::test::must(mov::view::PaletteSlot::make(0))});
  REQUIRE(facts.at.has_value());
  CHECK(facts.at.transform(&mov::core::Location::lat) ==
        std::optional{44.3917});

  // A catalog station's facts, from the same table.
  const mov::app::StationFacts buoy = mov::app::facts_of(
      rig.layers, rig.projects,
      view::CatalogRef<mov::core::provider::Ndbc>{
          .id =
              *mov::core::StationId<mov::core::provider::Ndbc>::make("PNSB1")});
  CHECK(buoy.token == QStringLiteral("ndbc"));
  CHECK(buoy.name == QStringLiteral("Pensacola buoy"));
  CHECK_FALSE(buoy.from_project());
  CHECK(std::get<mov::app::CatalogSource>(buoy.source).provider ==
        mov::core::DataSource::ndbc);

  // Gone with its layer: only the project token stays.
  rig.projects.remove(0);
  const mov::app::StationFacts gone =
      mov::app::facts_of(rig.layers, rig.projects, ref);
  CHECK(gone.from_project());
  CHECK(gone.layer_color() == mov::app::LayerColor{});
  CHECK(gone.label.isEmpty());
  CHECK_FALSE(gone.at.has_value());
}

TEST_CASE("a tap picks a shown project station", "[app][project_layers]") {
  mov::test::app::PointerRig rig;
  // A station of its own, away from the catalogs' at Pensacola.
  const auto id = add(rig.projects, "io/imeds/msl_small.imeds",
                      QStringLiteral("msl_small.imeds"));
  rig.camera.setView(
      mov::test::MapView{.centre = mov::test::location(39.355, -74.4183),
                         .zoom = 8,
                         .width = 800,
                         .height = 600}
          .box());
  rig.pointer.tapAt({400, 300});
  CHECK(rig.selection.station() ==
        std::optional<view::StationRef>{
            view::ProjectStationRef{.layer = id, .station = 0}});

  // Hidden, it is not picked.
  rig.selection.clear();
  rig.projects.setShown(0, false);
  rig.pointer.tapAt({400, 300});
  CHECK_FALSE(rig.selection.station().has_value());
}
