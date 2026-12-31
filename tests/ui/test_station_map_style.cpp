// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// StationMapStyle.qml's declarations (docs/gui-design.md §5.2): the plugin
// stacks layers in the order they are declared, so the circle layers must
// be view's catalog layer table bottom to top, each glyph layer right above
// its circle layer, then the compared stations' marks around the hover and
// selection rings, with the ids StationStyle gives. Loaded without a map: the
// Style collects its parameters on its own.

#include <QJsonArray>
#include <QJsonObject>
#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "control_checklist.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/catalog_startup.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/map_marks.hpp"
#include "mov/app/map_settings.hpp"
#include "mov/app/mapbox_setting.hpp"
#include "mov/app/mapbox_token_check.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/settings_writer.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/qnam_transport.hpp"
#include "mov/providers/update_check.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/fake_mapbox_check.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/map/glyph_sprite.hpp"
#include "mov/ui/map/station_style.hpp"
#include "mov/ui/maplibre_tile_cache.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/station_ref.hpp"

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
  mov::test::providers::DataProviderSet providers{network};
  mov::providers::UpdateCheck update_check{network};
  const mov::app::SecretStore secrets{
      mov::app::SecretStoreOptions::files_only(dir / "secrets")};
  mov::test::FakeMapboxCheck mapbox_check;
  const std::filesystem::path map_cache_dir = dir / "map";
  mov::ui::MapLibreTileCacheClearer clearer;
  mov::app::NetcdfQueue netcdf;
  QThreadPool image_pool;
  mov::app::AppState state{{.clock = time,
                            .timer_source = time,
                            .chart_timers = time,
                            .zones = zones,
                            .settings_report = report,
                            .settings_store = store,
                            .settings_writer = writer,
                            .catalogs = catalogs,
                            .map_cache_dir = map_cache_dir,
                            .tile_cache_clearer = clearer,
                            .network = network,
                            .providers = providers.refs(),
                            .usgs_key_step = mov::app::no_usgs_key,
                            .update_check = update_check,
                            .secrets = secrets,
                            .mapbox_check = mapbox_check,
                            .netcdf = netcdf,
                            .chart_page = {},
                            .plot_page = {},
                            .image_pool = image_pool,
                            .home_country = std::nullopt}};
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

  // Every parameter, in the order the style adds them (its children are
  // made in that order): the plugin applies them so.
  std::vector<Layer> sources;
  std::vector<std::string> images;
  std::vector<Layer> declared;
  std::vector<std::string> filters;
  for (QObject* child : style->children()) {
    const std::string id = child->property("styleId").toString().toStdString();
    if (child->inherits("QMapLibre::SourceParameter")) {
      sources.push_back(
          {.id = id, .type = child->property("type").toString().toStdString()});
    } else if (child->inherits("QMapLibre::ImageParameter")) {
      images.push_back(id);
    } else if (child->inherits("QMapLibre::LayerParameter")) {
      declared.push_back(
          {.id = id, .type = child->property("type").toString().toStdString()});
      // The bench finds a layer by its style id.
      CHECK(child->objectName().toStdString() == id);
    } else if (child->inherits("QMapLibre::FilterParameter")) {
      filters.push_back(id);
    }
  }

  // One GeoJSON source per catalog provider, in network order, then the
  // project layers', the high-water marks', the compared stations', then the
  // rings'.
  std::vector<Layer> expected_sources;
  std::vector<std::string> expected_images;
  for (const mov::view::NetworkInfo& row : mov::view::network_table) {
    const mov::ui::SourceStyleIds ids = mov::ui::style_ids(row.source);
    expected_sources.push_back({.id = ids.source, .type = "geojson"});
    if (ids.glyph) {
      expected_images.push_back(ids.glyph->image);
    }
  }
  for (const char* const theme : {"-light", "-dark"}) {
    for (const char letter : {'A', 'B', 'C', 'D', 'E', 'F'}) {
      expected_images.push_back(std::string{"compare-"} + letter + theme);
    }
  }
  expected_sources.push_back(
      {.id = std::string{mov::ui::project_style_ids.source},
       .type = "geojson"});
  expected_sources.push_back(
      {.id = std::string{mov::ui::hwm_source_id}, .type = "geojson"});
  expected_sources.push_back(
      {.id = std::string{mov::ui::compare_source_id}, .type = "geojson"});
  for (const mov::ui::Ring ring :
       {mov::ui::Ring::hover, mov::ui::Ring::selection}) {
    expected_sources.push_back(
        {.id = std::string{mov::ui::style_ids(ring).source},
         .type = "geojson"});
  }
  CHECK(sources == expected_sources);
  CHECK(images == expected_images);

  // Bottom to top: the catalog table reversed, each circle layer followed
  // by its glyph layer, if it has one, then the project layers (above
  // every catalog layer, view::project_layer_rank, decision 108).
  std::vector<Layer> expected;
  using mov::ui::HwmStyleLayer;
  std::vector<std::string> expected_filters{
      std::string{mov::ui::project_fill_id},
      std::string{mov::ui::project_style_ids.layer},
      std::string{mov::ui::style_id(HwmStyleLayer::edge)},
      std::string{mov::ui::style_id(HwmStyleLayer::disc)},
      "selected-" + std::string{mov::ui::style_id(HwmStyleLayer::edge)},
      "selected-" + std::string{mov::ui::style_id(HwmStyleLayer::disc)}};
  for (const mov::view::CatalogLayer layer :
       mov::view::every_catalog_layer | std::views::reverse) {
    const mov::ui::LayerStyleIds ids = mov::ui::style_ids(layer);
    expected.push_back({.id = ids.circle, .type = "circle"});
    expected_filters.push_back(ids.circle);
    if (ids.glyph) {
      expected.push_back({.id = ids.glyph->layer, .type = "symbol"});
      expected_filters.push_back(ids.glyph->layer);
    }
    // Then the same over the selection's source (below).
    expected_filters.push_back("selected-" + ids.circle);
    if (ids.glyph) {
      expected_filters.push_back("selected-" + ids.glyph->layer);
    }
  }
  // The high-water marks between them (hwm_layer_rank), over what fills the
  // project stations' rings.
  expected.push_back(
      {.id = std::string{mov::ui::project_fill_id}, .type = "circle"});
  // The selected one again, over the others.
  for (const std::string& prefix : {std::string{}, std::string{"selected-"}}) {
    for (const HwmStyleLayer layer :
         {HwmStyleLayer::edge, HwmStyleLayer::disc}) {
      expected.push_back({.id = prefix + std::string{mov::ui::style_id(layer)},
                          .type = "circle"});
    }
  }
  expected.push_back(
      {.id = std::string{mov::ui::project_style_ids.layer}, .type = "circle"});
  // Then the selected station's own marker, in the catalog layers' order.
  for (const mov::view::CatalogLayer layer :
       mov::view::every_catalog_layer | std::views::reverse) {
    const mov::ui::LayerStyleIds ids = mov::ui::style_ids(layer);
    expected.push_back({.id = "selected-" + ids.circle, .type = "circle"});
    if (ids.glyph) {
      expected.push_back(
          {.id = "selected-" + ids.glyph->layer, .type = "symbol"});
    }
  }
  // Then the compared stations' rings, each over its halo, the highlighted
  // one's over the others', the hover's and the selection's ring, and over
  // them all the compared stations' letters, the highlighted one's last;
  // the hover's and the selection's ring each over its halo
  // (docs/gui-design.md §5.2, layers 6 to 9).
  using mov::ui::CompareLayer;
  for (const bool highlighted : {false, true}) {
    for (const CompareLayer layer : {CompareLayer::halo, CompareLayer::ring}) {
      expected.push_back(
          {.id = std::string{mov::ui::style_id(layer, highlighted)},
           .type = "circle"});
    }
  }
  for (const mov::ui::Ring ring :
       {mov::ui::Ring::hover, mov::ui::Ring::selection}) {
    expected.push_back(
        {.id = std::string{mov::ui::halo_style_id(ring)}, .type = "circle"});
    expected.push_back(
        {.id = std::string{mov::ui::style_ids(ring).layer}, .type = "circle"});
  }
  for (const bool highlighted : {false, true}) {
    expected.push_back({.id = std::string{mov::ui::style_id(
                            CompareLayer::letter, highlighted)},
                        .type = "symbol"});
  }
  for (const CompareLayer layer :
       {CompareLayer::halo, CompareLayer::ring, CompareLayer::letter}) {
    for (const bool highlighted : {false, true}) {
      expected_filters.emplace_back(mov::ui::style_id(layer, highlighted));
    }
  }
  CHECK(declared == expected);
  CHECK(filters == expected_filters);

  // A theme switch names the letters' other images and replaces the pixels of
  // none, and high contrast changes none (GlyphSprite's rule).
  using Sources = std::map<std::string, QString>;
  const auto letter_images = [style] {
    Sources found;
    for (const QObject* const child : style->children()) {
      const std::string id =
          child->property("styleId").toString().toStdString();
      if (child->inherits("QMapLibre::ImageParameter") and
          id.starts_with("compare-")) {
        found.emplace(id, child->property("source").toString());
      }
    }
    return found;
  };
  const auto shown_theme = [style] {
    const auto* const layer = style->findChild<const QObject*>(
        QString::fromUtf8(mov::ui::style_id(CompareLayer::letter, false)));
    REQUIRE(layer != nullptr);
    return layer->property("layout")
        .toJsonObject()["icon-image"]
        .toArray()
        .last()
        .toString();
  };
  const auto missing = [&letter_images] {
    return mov::core::to_vector(letter_images() |
                                std::views::filter([](const auto& image) {
                                  return image.second.isEmpty();
                                }) |
                                std::views::keys);
  };
  const bool all_drawn = mov::test::drive_until(
      [&missing] { return missing().empty(); }, std::chrono::seconds{10});
  CAPTURE(missing());
  REQUIRE(all_drawn);
  const Sources drawn = letter_images();
  CHECK(shown_theme() == "-light");
  mov::test::set_token_input(harness, "dark", true);
  CHECK(shown_theme() == "-dark");
  mov::test::set_token_input(harness, "highContrast", true);
  // A sprite whose inputs changed is drawn at the next turn of the event loop:
  // before this call, which was queued after it.
  bool turned = false;
  QMetaObject::invokeMethod(
      &harness.root(), [&turned] { turned = true; }, Qt::QueuedConnection);
  REQUIRE(mov::test::drive_until([&turned] { return turned; },
                                 std::chrono::seconds{10}));
  int letters = 0;
  for (const auto* const sprite :
       style->findChildren<const mov::ui::GlyphSprite*>()) {
    if (sprite->name().startsWith(QStringLiteral("compare-"))) {
      ++letters;
      CHECK(sprite->drawn() == 1);
    }
  }
  CHECK(letters == 12);
  CHECK(letter_images() == drawn);
}

// docs/gui-design.md §5.2: over satellite imagery the marks are the light
// theme's in both themes, on halos and with the hollow ones filled.
TEST_CASE("StationMapStyle draws the marks for the ground they lie on",
          "[station-style]") {
  mov::test::ManualTime time{start};
  const mov::test::FakeZones zones{{"UTC"}};
  const mov::test::ScratchDir dir;
  const mov::app::SettingsReport report{};
  mov::app::SettingsStore store{mov::view::UserSettings{}};
  const mov::app::SettingsWriter writer{store, time, dir / "settings.ini",
                                        mov::view::UserSettings{}};
  mov::providers::Network network{
      mov::providers::NetworkOptions{},
      std::make_unique<mov::providers::QnamTransport>()};
  mov::providers::CatalogStore catalogs{network, dir / "stations"};
  mov::test::providers::DataProviderSet providers{network};
  mov::providers::UpdateCheck update_check{network};
  const mov::app::SecretStore secrets{
      mov::app::SecretStoreOptions::files_only(dir / "secrets")};
  mov::test::FakeMapboxCheck mapbox_check;
  const std::filesystem::path map_cache_dir = dir / "map";
  mov::ui::MapLibreTileCacheClearer clearer;
  mov::app::NetcdfQueue netcdf;
  QThreadPool image_pool;
  mov::app::AppState state{{.clock = time,
                            .timer_source = time,
                            .chart_timers = time,
                            .zones = zones,
                            .settings_report = report,
                            .settings_store = store,
                            .settings_writer = writer,
                            .catalogs = catalogs,
                            .map_cache_dir = map_cache_dir,
                            .tile_cache_clearer = clearer,
                            .network = network,
                            .providers = providers.refs(),
                            .usgs_key_step = mov::app::no_usgs_key,
                            .update_check = update_check,
                            .secrets = secrets,
                            .mapbox_check = mapbox_check,
                            .netcdf = netcdf,
                            .chart_page = {},
                            .plot_page = {},
                            .image_pool = image_pool,
                            .home_country = std::nullopt}};
  mov::test::QuickHarness harness;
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
  const auto paint = [style](std::string_view id, const char* key) {
    const auto* const layer =
        style->findChild<const QObject*>(QString::fromUtf8(id));
    REQUIRE(layer != nullptr);
    return layer->property("paint").toJsonObject()[key].toString();
  };
  const auto halo_shown = [style](mov::ui::Ring ring) {
    const auto* const layer = style->findChild<const QObject*>(
        QString::fromUtf8(mov::ui::halo_style_id(ring)));
    REQUIRE(layer != nullptr);
    return layer->property("layout").toJsonObject()["visibility"] == "visible";
  };
  using mov::ui::Ring;
  using mov::view::CatalogLayer;
  const std::string gauge = mov::ui::style_ids(CatalogLayer::usgs).circle;
  const std::string prediction =
      mov::ui::style_ids(CatalogLayer::coops_predictions).circle;
  const std::string_view selection = mov::ui::style_ids(Ring::selection).layer;
  const QString light_fill = paint(gauge, "circle-color");
  const QString light_ring = paint(selection, "circle-stroke-color");
  const QString hollow = QStringLiteral("rgba(0, 0, 0, 0)");
  const QString white = QStringLiteral("rgba(255, 255, 255, 1)");
  CHECK(paint(prediction, "circle-color") == hollow);
  CHECK_FALSE(halo_shown(Ring::selection));

  // The dark theme on its own basemap has its own colors.
  mov::test::set_token_input(harness, "dark", true);
  CHECK(paint(gauge, "circle-color") != light_fill);
  CHECK(paint(selection, "circle-stroke-color") != light_ring);
  CHECK_FALSE(halo_shown(Ring::selection));

  REQUIRE(state.mapbox()->save(QStringLiteral("pk.test-token")));
  REQUIRE(mov::test::drive_until(
      [&] {
        if (mapbox_check.waiting() > 0) {
          mapbox_check.answer(mov::app::MapboxVerdict::accepted);
        }
        return not state.mapbox()->busy();
      },
      std::chrono::seconds{10}));
  state.mapSettings()->choose(mov::view::Basemap::mapbox_satellite);
  REQUIRE(state.mapSettings()->imagery());
  for (const bool dark : {true, false}) {
    INFO("dark " << dark);
    mov::test::set_token_input(harness, "dark", dark);
    CHECK(paint(gauge, "circle-color") == light_fill);
    CHECK(paint(gauge, "circle-stroke-color") == white);
    CHECK(paint(prediction, "circle-color") == white);
    // Under the marks: the rings themselves stay hollow.
    CHECK(paint(mov::ui::project_fill_id, "circle-color") == white);
    CHECK(paint(mov::ui::project_style_ids.layer, "circle-color") == hollow);
    CHECK(paint(selection, "circle-stroke-color") == light_ring);
    for (const Ring ring : {Ring::hover, Ring::selection}) {
      CHECK(halo_shown(ring));
      CHECK(paint(mov::ui::halo_style_id(ring), "circle-stroke-color") ==
            white);
    }
  }

  // Mapbox's street map is no imagery.
  state.mapSettings()->choose(mov::view::Basemap::mapbox_streets);
  CHECK(paint(prediction, "circle-color") == hollow);
  CHECK_FALSE(halo_shown(Ring::hover));
}

TEST_CASE("StationMapStyle binds each catalog source to its provider's layer",
          "[station-style]") {
  mov::test::ManualTime time{start};
  const mov::test::FakeZones zones{{"UTC"}};
  const mov::test::ScratchDir dir;
  const mov::app::SettingsReport report{};
  mov::app::SettingsStore store{mov::view::UserSettings{}};
  const mov::app::SettingsWriter writer{store, time, dir / "settings.ini",
                                        mov::view::UserSettings{}};
  mov::providers::Network network{
      mov::providers::NetworkOptions{},
      std::make_unique<mov::providers::QnamTransport>()};
  mov::providers::CatalogStore catalogs{network, dir / "stations"};
  mov::test::providers::DataProviderSet providers{network};
  mov::providers::UpdateCheck update_check{network};
  const mov::app::SecretStore secrets{
      mov::app::SecretStoreOptions::files_only(dir / "secrets")};
  mov::test::FakeMapboxCheck mapbox_check;
  const std::filesystem::path map_cache_dir = dir / "map";
  mov::ui::MapLibreTileCacheClearer clearer;
  mov::app::NetcdfQueue netcdf;
  QThreadPool image_pool;
  mov::app::AppState state{{.clock = time,
                            .timer_source = time,
                            .chart_timers = time,
                            .zones = zones,
                            .settings_report = report,
                            .settings_store = store,
                            .settings_writer = writer,
                            .catalogs = catalogs,
                            .map_cache_dir = map_cache_dir,
                            .tile_cache_clearer = clearer,
                            .network = network,
                            .providers = providers.refs(),
                            .usgs_key_step = mov::app::no_usgs_key,
                            .update_check = update_check,
                            .secrets = secrets,
                            .mapbox_check = mapbox_check,
                            .netcdf = netcdf,
                            .chart_page = {},
                            .plot_page = {},
                            .image_pool = image_pool,
                            .home_country = std::nullopt}};
  mov::test::QuickHarness harness;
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

  const auto data_of = [style](const std::string& id) {
    for (QObject* child : style->children()) {
      if (child->inherits("QMapLibre::SourceParameter") and
          child->property("styleId").toString().toStdString() == id) {
        return child->property("data").toString();
      }
    }
    return QStringLiteral("(no source)");
  };
  const QString empty =
      QStringLiteral(R"({"type":"FeatureCollection","features":[]})");
  const std::string ndbc_source =
      mov::ui::style_ids(mov::core::DataSource::ndbc).source;
  CHECK(data_of(ndbc_source) == empty);

  using mov::core::provider::Ndbc;
  auto read = mov::io::parse_station_catalog(
      mov::test::catalog_text(
          "ndbc",
          R"({"id":"PNSB1","name":"Pensacola buoy","lon":-87.20296,"lat":30.4044,"ndbc":{"platform_type":"buoy"}})"),
      start, {});
  REQUIRE(read.has_value());
  auto* const catalog = std::get_if<mov::io::Catalog<Ndbc>>(&read->value);
  REQUIRE(catalog != nullptr);
  auto built = mov::app::build_layer<Ndbc>(
      std::make_shared<const mov::io::Catalog<Ndbc>>(std::move(*catalog)));
  REQUIRE(built.has_value());
  state.stationLayers()->install<Ndbc>(*std::move(built));

  const QString& installed = state.stationLayers()->source<Ndbc>().geoJson();
  REQUIRE(not installed.isEmpty());
  CHECK(data_of(ndbc_source) == installed);
  // The compared stations' source is the marks'.
  const auto pensacola = mov::core::StationId<Ndbc>::make("PNSB1");
  REQUIRE(pensacola.has_value());
  const std::string compare{mov::ui::compare_source_id};
  CHECK(data_of(compare) == empty);
  state.compare().set().add(mov::view::CatalogRef<Ndbc>{.id = *pensacola});
  CHECK(data_of(compare) == state.mapMarks()->compared());
  CHECK(data_of(compare) != empty);
  // The other providers' sources are untouched.
  CHECK(data_of(mov::ui::style_ids(mov::core::DataSource::usgs).source) ==
        empty);
}
