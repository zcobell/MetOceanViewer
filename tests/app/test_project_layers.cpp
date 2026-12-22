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
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "map_pointer_rig.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/station_table.hpp"
#include "mov/io/file_type.hpp"
#include "mov/io/imeds.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/station_ref.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::ProjectLayerListModel;
namespace io = mov::io;
namespace view = mov::view;

[[nodiscard]] std::shared_ptr<const mov::core::StationTable> table_of(
    std::string_view fixture) {
  auto read = io::read_imeds(mov::test::fixture(fixture), io::ReadContext{});
  REQUIRE(read);
  return std::make_shared<const mov::core::StationTable>(
      std::move(read->value.table));
}

/// Adds `fixture` (an IMEDS file) to `projects` as a layer; its id.
view::LayerId add(ProjectLayerListModel& projects, std::string_view fixture,
                  QString name) {
  const view::LayerId id = projects.reserve_id();
  auto built = mov::app::build_project_layer(
      id, std::move(name), QString{}, io::FileType::imeds, table_of(fixture));
  REQUIRE(built);
  projects.add(id, *std::move(built));
  return id;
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

}  // namespace

TEST_CASE("a project layer's Data row", "[app][project_layers]") {
  ProjectLayerListModel projects;
  const auto changed = count(projects, &ProjectLayerListModel::changed);
  const auto first = add(projects, "io/imeds/msl_small.imeds",
                         QStringLiteral("msl_small.imeds"));
  const auto second = add(projects, "io/imeds/mllw_small.imeds",
                          QStringLiteral("mllw_small.imeds"));
  CHECK(first != second);
  REQUIRE(projects.count() == 2);
  CHECK(*changed == 2);
  using R = ProjectLayerListModel::Role;
  CHECK(role(projects, 0, R::NameRole) == QStringLiteral("msl_small.imeds"));
  CHECK(role(projects, 0, R::KindRole) == QStringLiteral("IMEDS"));
  const QString detail = role(projects, 0, R::DetailRole).toString();
  CHECK(detail.startsWith(QStringLiteral("2 stations")));
  CHECK(detail.contains(QStringLiteral("2015")));
  // The next palette slot each.
  CHECK(role(projects, 0, R::SlotRole) == 0);
  CHECK(role(projects, 1, R::SlotRole) == 1);
  CHECK(role(projects, 0, R::ShownRole) == true);
  CHECK(role(projects, 0, R::CanZoomRole) == true);
  CHECK_FALSE(role(projects, 2, R::NameRole).isValid());
  CHECK(projects.roleNames().value(R::SlotRole) == "paletteSlot");
}

TEST_CASE("show, hide, Zoom to and Remove", "[app][project_layers]") {
  ProjectLayerListModel projects;
  const auto id = add(projects, "io/imeds/msl_small.imeds",
                      QStringLiteral("msl_small.imeds"));
  const auto changed = count(projects, &ProjectLayerListModel::changed);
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
  const QVariantMap map_layer = projects.mapLayers().front().toMap();
  CHECK(map_layer.value(QStringLiteral("property")) ==
        QStringLiteral("layer_%1").arg(id.value()));
  CHECK(map_layer.value(QStringLiteral("shown")) == false);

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

TEST_CASE("the map's source holds every layer's stations",
          "[app][project_layers]") {
  ProjectLayerListModel projects;
  const auto first =
      add(projects, "io/imeds/msl_small.imeds", QStringLiteral("a"));
  const auto second =
      add(projects, "io/imeds/mllw_small.imeds", QStringLiteral("b"));
  REQUIRE(mov::test::drive_until(
      [&] {
        return projects.geoJson().contains(
                   QStringLiteral("layer_%1").arg(first.value())) and
               projects.geoJson().contains(
                   QStringLiteral("layer_%1").arg(second.value()));
      },
      30s));
  projects.remove(0);
  REQUIRE(mov::test::drive_until(
      [&] {
        return not projects.geoJson().contains(
            QStringLiteral("layer_%1").arg(first.value()));
      },
      30s));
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
  CHECK(facts.source == QStringLiteral("project"));
  CHECK(facts.source_label == QStringLiteral("msl_small.imeds"));
  CHECK(facts.slot == view::PaletteSlot::make(0));
  REQUIRE(facts.at.has_value());
  CHECK(facts.at.transform(&mov::core::Location::lat) ==
        std::optional{44.3917});

  // A catalog station's facts, from the same table.
  const mov::app::StationFacts buoy = mov::app::facts_of(
      rig.layers, rig.projects,
      view::CatalogRef<mov::core::provider::Ndbc>{
          .id =
              *mov::core::StationId<mov::core::provider::Ndbc>::make("PNSB1")});
  CHECK(buoy.source == QStringLiteral("ndbc"));
  CHECK(buoy.name == QStringLiteral("Pensacola buoy"));
  CHECK_FALSE(buoy.slot.has_value());

  // Gone with its layer.
  rig.projects.remove(0);
  const mov::app::StationFacts gone =
      mov::app::facts_of(rig.layers, rig.projects, ref);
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
  CHECK(rig.selection.current() ==
        std::optional<view::StationRef>{
            view::ProjectStationRef{.layer = id, .station = 0}});

  // Hidden, it is not picked.
  rig.selection.clear();
  rig.projects.setShown(0, false);
  rig.pointer.tapAt({400, 300});
  CHECK_FALSE(rig.selection.current().has_value());
}
