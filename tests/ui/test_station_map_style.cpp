// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// StationMapStyle.qml's declarations (docs/gui-design.md §5.2): the plugin
// stacks layers in the order they are declared, so the circle layers must
// be view's catalog layer table bottom to top, each glyph layer right above
// its circle layer, then the hover and selection rings, with the ids
// StationStyle gives. Loaded without a map: the Style collects its
// parameters on its own.

#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <memory>
#include <ranges>
#include <string>
#include <vector>

#include "mov/app/app_state.hpp"
#include "mov/app/catalog_startup.hpp"
#include "mov/app/mapbox_token_check.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/settings_writer.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/qnam_transport.hpp"
#include "mov/providers/update_check.hpp"
#include "mov/test/fake_mapbox_check.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/map/station_style.hpp"
#include "mov/ui/maplibre_tile_cache.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_layer.hpp"

namespace {

// 2026-12-15T00:00:00Z
constexpr mov::core::Time start{std::chrono::sys_days{
    std::chrono::year{2026} / std::chrono::December / 15}};

struct Layer {
  std::string id;
  std::string type;
  friend bool operator==(const Layer&, const Layer&) = default;
};

}  // namespace

TEST_CASE("StationMapStyle stacks the layers in view's draw order",
          "[station-style]") {
  mov::test::ManualTime time{start};
  const mov::test::FakeZones zones{{"UTC"}};
  const mov::test::ScratchDir dir;
  const mov::app::SettingsReport report{};
  mov::app::SettingsStore store{mov::view::UserSettings{}};
  const mov::app::SettingsWriter writer{store, time, dir / "settings.ini",
                                        mov::view::UserSettings{}};
  // Never asked: the startup is not started.
  mov::providers::Network network{
      mov::providers::NetworkOptions{},
      std::make_unique<mov::providers::QnamTransport>()};
  mov::providers::CatalogStore catalogs{network, dir / "stations"};
  mov::providers::CoopsProvider coops{network};
  mov::providers::UsgsProvider usgs{network};
  mov::providers::NdbcProvider ndbc{network};
  mov::providers::UpdateCheck update_check{network};
  const mov::app::SecretStore secrets{
      mov::app::SecretStoreOptions::files_only(dir / "secrets")};
  mov::test::FakeMapboxCheck mapbox_check;
  const std::filesystem::path map_cache_dir = dir / "map";
  mov::ui::MapLibreTileCacheClearer clearer;
  mov::app::NetcdfQueue netcdf;
  mov::app::AppState state{
      {.clock = time,
       .timer_source = time,
       .zones = zones,
       .settings_report = report,
       .settings_store = store,
       .settings_writer = writer,
       .catalogs = catalogs,
       .map_cache_dir = map_cache_dir,
       .tile_cache_clearer = clearer,
       .network = network,
       .providers = {.coops = coops, .usgs = usgs, .ndbc = ndbc},
       .usgs_key_step = mov::app::no_usgs_key,
       .update_check = update_check,
       .secrets = secrets,
       .mapbox_check = mapbox_check,
       .netcdf = netcdf}};
  mov::test::QuickHarness harness;
  // A pointer, not a reference: GCC's -Wdangling-reference cannot see that
  // the object lives in the harness, not in load()'s result.
  const QObject* const style = &mov::test::require_loaded(harness.load(
      QStringLiteral("MetOceanViewer"), QStringLiteral("StationMapStyle"),
      {{QStringLiteral("stationLayers"),
        QVariant::fromValue(static_cast<QObject*>(state.stationLayers()))},
       {QStringLiteral("mapSettings"),
        QVariant::fromValue(static_cast<QObject*>(state.mapSettings()))},
       {QStringLiteral("mapMarks"),
        QVariant::fromValue(static_cast<QObject*>(state.mapMarks()))},
       {QStringLiteral("projectLayers"),
        QVariant::fromValue(static_cast<QObject*>(state.projectLayers()))},
       {QStringLiteral("devicePixelRatio"), 1.0}}));

  std::vector<Layer> declared;
  for (QObject* child : style->children()) {
    if (child->inherits("QMapLibre::LayerParameter")) {
      declared.push_back(
          {.id = child->property("styleId").toString().toStdString(),
           .type = child->property("type").toString().toStdString()});
    }
  }

  // Bottom to top: the catalog table reversed, each circle layer followed
  // by its glyph layer, if it has one, then the project layers (above
  // every catalog layer, view::project_layer_rank, decision 108).
  std::vector<Layer> expected;
  for (const mov::view::CatalogLayer layer :
       mov::view::every_catalog_layer | std::views::reverse) {
    const mov::ui::LayerStyleIds ids = mov::ui::style_ids(layer);
    expected.push_back({.id = std::string{ids.circle}, .type = "circle"});
    if (not ids.glyph.empty()) {
      expected.push_back({.id = std::string{ids.glyph}, .type = "symbol"});
    }
  }
  expected.push_back(
      {.id = std::string{mov::ui::project_style_ids.layer}, .type = "circle"});
  // Then the rings, the selection's on top (docs/gui-design.md §5.2,
  // layers 6 and 7).
  for (const mov::ui::Ring ring :
       {mov::ui::Ring::hover, mov::ui::Ring::selection}) {
    expected.push_back(
        {.id = std::string{mov::ui::style_ids(ring).layer}, .type = "circle"});
  }
  CHECK(declared == expected);
}
