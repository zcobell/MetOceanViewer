// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// GUI tests (label gui): they render, so they need a display and OpenGL. On
// Linux they run under xvfb-run with Mesa (tests/CMakeLists.txt).

#include <QColor>
#include <QCoreApplication>
#include <QCursor>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLatin1String>
#include <QList>
#include <QMetaEnum>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRect>
#include <QRectF>
#include <QScreen>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QUrlQuery>
#include <QVariant>
#include <QVariantMap>
#include <QWindow>
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "../app/all_stations_rig.hpp"
#include "../app/chart_test_support.hpp"
#include "../app/project_layer_fixtures.hpp"
#include "../app/run_pair_support.hpp"
#include "control_checklist.hpp"
#include "maplibre_provider.hpp"
#include "mov/app/add_data.hpp"
#include "mov/app/all_stations.hpp"
#include "mov/app/app_services.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/catalog_startup.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/compare_chart_feed.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/comparison_card.hpp"
#include "mov/app/details.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/export.hpp"
#include "mov/app/file_saver.hpp"
#include "mov/app/first_run.hpp"
#include "mov/app/map_settings.hpp"
#include "mov/app/mapbox_setting.hpp"
#include "mov/app/menu_list_model.hpp"
#include "mov/app/network_tree_list_model.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/quit_guard.hpp"
#include "mov/app/recent_sessions.hpp"
#include "mov/app/refresh_outcome.hpp"
#include "mov/app/refresh_toasts.hpp"
#include "mov/app/saved_stations.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/app/session_commands.hpp"
#include "mov/app/sessions.hpp"
#include "mov/app/settings_page.hpp"
#include "mov/app/side_panel_state.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/station_search.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/manual_animation.hpp"
#include "mov/test/plain_text.hpp"
#include "mov/test/pointer.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qml_warnings.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/app_identity.hpp"
#include "mov/ui/application.hpp"
#include "mov/ui/files_to_open.hpp"
#include "mov/ui/maplibre_tile_cache.hpp"
#include "mov/ui/renderer.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/frosting.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"
#include "recorded_answers.hpp"
#include "shell_rig.hpp"
#include "station_rig.hpp"

using namespace std::chrono_literals;

namespace {

// The background colour of tests/fixtures/ui/background-style.json.
const QColor fixture_background{0x12, 0xab, 0x34};

// Loads the composition root's main window and waits until it is exposed.
// The caller holds a mov::test::QmlWarnings on root.engine(), so every QML
// warning fails the test.
// Nothing moves in it, on a machine with a GPU either, unless `properties` say
// so.
QQuickWindow& load_main_window(mov::ui::CompositionRoot& root,
                               QVariantMap properties = {}) {
  if (not properties.contains(QStringLiteral("motion"))) {
    properties.insert(QStringLiteral("motion"), false);
  }
  const auto loaded = root.load_main_window(properties);
  INFO((loaded ? QString{} : loaded.error()).toStdString());
  REQUIRE(loaded.has_value());
  QQuickWindow& window = **loaded;
  // The window's required property is the root's AppState.
  const std::string state_property{
      mov::ui::app_identity::main_window_state_property};
  REQUIRE(window.property(state_property.c_str()).value<QObject*>() ==
          &root.state());
  REQUIRE(mov::test::drive_until([&window] { return window.isExposed(); }, 5s));
  return window;
}

// Waits until the Qt Location Map (MapView.map) is ready: the plugin has
// created and sized its map. Independent of the network.
void wait_for_map(const QQuickWindow& window) {
  const auto* const map_view =
      window.findChild<QObject*>(QStringLiteral("mapView"));
  REQUIRE(map_view != nullptr);
  const auto* const map = map_view->property("map").value<QObject*>();
  REQUIRE(map != nullptr);
  REQUIRE(mov::test::drive_until(
      [map] { return map->property("mapReady").toBool(); }, 30s));
}

// A pixel of the map: between the top bar and a first start's welcome card,
// which reaches up to the window's middle.
QColor map_area_pixel(QQuickWindow& window) {
  const QImage image = window.grabWindow();
  return image.pixelColor(image.width() / 2, image.height() / 4);
}

// How long the frames must have stood still for a picture.
// After the map moved, changed its size or its style: its tiles and labels
// come over the network, one by one.
constexpr auto map_quiet = 1500ms;
// After a change of the cards alone: longer than any of their transitions
// (at most Tokens.durationLong, 300 ms).
constexpr auto cards_quiet = 500ms;

// Waits until the window's frames have stopped changing for `quiet`, for at
// most `timeout`. Returns whether they settled.
bool wait_for_settled_frames(
    QQuickWindow& window, const std::chrono::milliseconds timeout,
    const std::chrono::milliseconds quiet = map_quiet) {
  QImage last;
  QElapsedTimer unchanged;
  unchanged.start();
  return mov::test::drive_until(
      [&] {
        QImage frame = window.grabWindow();
        if (frame != last) {
          last = std::move(frame);
          unchanged.restart();
          return false;
        }
        return unchanged.durationElapsed() >= quiet;
      },
      timeout);
}

// Saves the window's current frame as MOV_SCREENSHOT_DIR/<name> and returns
// the path.
QString save_screenshot(QQuickWindow& window, const char* name) {
  const QImage frame = window.grabWindow();
  REQUIRE_FALSE(frame.isNull());
  const QDir dir(QStringLiteral(MOV_SCREENSHOT_DIR));
  REQUIRE(dir.mkpath(QStringLiteral(".")));
  const QString path = dir.filePath(QString::fromUtf8(name));
  REQUIRE(frame.save(path));
  return path;
}

// The style `style` for every basemap, so the theme does not matter.
QStringList every_basemap(const QString& style) {
  // Parentheses: braces would make a list of these two values.
  // NOLINTNEXTLINE(modernize-return-braced-init-list)
  return QStringList(
      static_cast<qsizetype>(
          mov::view::service_styles(mov::view::BasemapService::openfreemap)
              .count),
      style);
}

bool same_colour(const QColor& a, const QColor& b) {
  constexpr int tolerance = 2;
  return std::abs(a.red() - b.red()) <= tolerance and
         std::abs(a.green() - b.green()) <= tolerance and
         std::abs(a.blue() - b.blue()) <= tolerance;
}

}  // namespace

// The walking skeleton's smoke test, with no network: MapLibre draws a local
// background-only style in a real GL context, inside the QML scene.
TEST_CASE("Main window: words in the map's place where it cannot be drawn",
          "[ui][map]") {
  const mov::test::ScratchDir dir;
  mov::ui::CompositionRoot root{
      mov::app::AppServicesOptions::in_directory(dir.path()),
      mov::ui::NoMapboxCheck{}};
  const mov::test::QmlWarnings warnings{root.engine()};
  const QString problem = QStringLiteral("The driver is too old.");
  QQuickWindow& window =
      load_main_window(root, {{QStringLiteral("mapProblem"), problem}});
  const auto* const words =
      window.findChild<QQuickItem*>(QStringLiteral("mapProblem"));
  REQUIRE(words != nullptr);
  CHECK(words->isVisible());
  CHECK(words->property("text").toString() == problem);
  // No map is made, now or when the basemap settles.
  CHECK_FALSE(mov::test::drive_until(
      [&window] {
        return window.findChild<QObject*>(QStringLiteral("mapView")) != nullptr;
      },
      1s));
}

TEST_CASE("The main window renders its map with MapLibre") {
  mov::test::require_maplibre_provider();

  const mov::test::ScratchDir dir;
  mov::ui::CompositionRoot root{
      mov::app::AppServicesOptions::in_directory(dir.path()),
      mov::ui::NoMapboxCheck{}};
  const mov::test::QmlWarnings warnings{root.engine()};
  const QString style =
      QUrl::fromLocalFile(
          QString::fromStdString(
              mov::test::fixture("ui/background-style.json").generic_string()))
          .toString();
  QQuickWindow& window = load_main_window(
      root, {{QStringLiteral("openFreeMapStyles"), every_basemap(style)}});
  // One main window per root.
  const auto again = root.load_main_window();
  REQUIRE_FALSE(again.has_value());
  CHECK(again.error().contains(QStringLiteral("loaded already")));
  wait_for_map(window);
  // Main.qml reports the view once the map is ready: the camera has one
  // without a pan.
  CHECK(mov::test::drive_until(
      [&root] { return root.state().mapCamera()->current().has_value(); }, 5s));

  const bool rendered = mov::test::drive_until(
      [&window] {
        return same_colour(map_area_pixel(window), fixture_background);
      },
      30s);
  INFO("map-area pixel: " << map_area_pixel(window).name().toStdString()
                          << ", expected "
                          << fixture_background.name().toStdString());
  if (not rendered) {
    const QString path = save_screenshot(window, "render-check-failure.png");
    UNSCOPED_INFO("frame saved to " << path.toStdString());
  }
  CHECK(rendered);

  // It stays drawn: a map with only its background in view went blank from
  // the second drawn frame on (the maplibre-native-qt port's note on
  // DrawableGL::draw). The plugin draws again 250 ms after the map is fully
  // loaded; then a pan draws more frames.
  static_cast<void>(mov::test::drive_until([] { return false; }, 2s));
  CHECK(same_colour(map_area_pixel(window), fixture_background));
  auto* const map_view =
      window.findChild<QQuickItem*>(QStringLiteral("mapView"));
  REQUIRE(map_view != nullptr);
  REQUIRE(QMetaObject::invokeMethod(map_view, "panBy", Q_ARG(int, 40),
                                    Q_ARG(int, 30)));
  static_cast<void>(mov::test::drive_until([] { return false; }, 1s));
  CHECK(same_colour(map_area_pixel(window), fixture_background));
}

// No catalog is loaded and no request sent before the window's first frame
// (docs/gui-design.md §4.5, P14); after it, the three layers come in.
TEST_CASE("The catalogs start after the main window's first frame",
          "[startup]") {
  mov::test::require_maplibre_provider();

  const mov::test::ScratchDir dir;
  auto options = mov::app::AppServicesOptions::in_directory(dir.path());
  auto log = std::make_shared<std::shared_ptr<mov::test::providers::FakeLog>>();
  options.transport = [log] {
    auto transport = std::make_unique<mov::test::providers::FakeTransport>(
        [](const mov::test::providers::HttpRequest&) {
          return mov::test::providers::FakeResponse{
              .what = mov::fetch::TransportErrc::host_not_found};
        });
    *log = transport->log();
    return transport;
  };
  mov::ui::CompositionRoot root{std::move(options), mov::ui::NoMapboxCheck{}};
  REQUIRE(*log != nullptr);
  const mov::test::QmlWarnings warnings{root.engine()};
  const QString style =
      QUrl::fromLocalFile(
          QString::fromStdString(
              mov::test::fixture("ui/background-style.json").generic_string()))
          .toString();
  const auto loaded = root.load_main_window(
      {{QStringLiteral("openFreeMapStyles"), every_basemap(style)}});
  REQUIRE(loaded.has_value());
  QQuickWindow& window = **loaded;
  root.start_catalogs_when_shown(window);

  // No frame yet: the event loop has not turned.
  const mov::app::CatalogStartup& startup = root.state().catalog_startup();
  mov::app::StationLayers& layers = *root.state().stationLayers();
  CHECK(not startup.is_ready());
  CHECK(not startup.load_report<mov::core::provider::Coops>().has_value());
  CHECK(not startup.load_report<mov::core::provider::Usgs>().has_value());
  CHECK(not startup.load_report<mov::core::provider::Ndbc>().has_value());
  CHECK((*log)->requests.empty());

  REQUIRE(mov::test::drive_until(
      [&] {
        return layers.layer<mov::core::provider::Coops>() and
               layers.layer<mov::core::provider::Usgs>() and
               layers.layer<mov::core::provider::Ndbc>();
      },
      60s));
  CHECK(mov::test::drive_until([&] { return startup.is_ready(); }, 30s));
}

// Main.qml binds the tokens' theme to Appearance (docs/gui-design.md §6.1):
// the user's choice reaches the window's colors, with no map needed.
TEST_CASE("The main window's tokens follow the user's theme") {
  mov::test::require_maplibre_provider();

  const mov::test::ScratchDir dir;
  mov::ui::CompositionRoot root{
      mov::app::AppServicesOptions::in_directory(dir.path()),
      mov::ui::NoMapboxCheck{}};
  const mov::test::QmlWarnings warnings{root.engine()};
  const QString style =
      QUrl::fromLocalFile(
          QString::fromStdString(
              mov::test::fixture("ui/background-style.json").generic_string()))
          .toString();
  const QQuickWindow* const window = &load_main_window(
      root, {{QStringLiteral("openFreeMapStyles"), every_basemap(style)}});
  auto* const tokens = root.engine().singletonInstance<QObject*>(
      "MetOceanViewer.Design", "Tokens");
  REQUIRE(tokens != nullptr);
  mov::app::Appearance& appearance = *root.state().appearance();
  const auto sunken = [tokens] {
    return tokens->property("surfaceSunken").value<QColor>();
  };

  // System: whatever the display says (Xvfb: Unknown, so light).
  CHECK(tokens->property("dark").toBool() == appearance.dark());

  appearance.setTheme(mov::app::Appearance::Theme::Light);
  CHECK_FALSE(tokens->property("dark").toBool());
  const QColor light = sunken();
  CHECK(window->color() == light);

  appearance.setTheme(mov::app::Appearance::Theme::Dark);
  CHECK(tokens->property("dark").toBool());
  CHECK(sunken() != light);
  CHECK(window->color() == sunken());
}

// The composition root's FrameTimerSource follows the window: what the chart
// draws is in the window's next frame, with no turn of the event loop between.
TEST_CASE("The main window's frames draw its chart") {
  namespace chart = mov::test::chart;
  mov::test::require_maplibre_provider();

  const mov::test::ScratchDir dir;
  mov::ui::CompositionRoot root{
      mov::app::AppServicesOptions::in_directory(dir.path()),
      mov::ui::NoMapboxCheck{}};
  QQuickWindow& window = load_main_window(root);
  mov::app::Chart& gauge = *root.state().details()->chart();
  mov::app::ChartSurface& surface = *gauge.panel();
  gauge.set_content(chart::content_from(chart::gauge_specs()),
                    mov::app::Reset{});
  surface.setGeometry(chart::panel_geometry());
  surface.setActive(true);
  CHECK_FALSE(surface.drawing().has_value());

  static_cast<void>(window.grabWindow());
  CHECK(surface.drawing().has_value());
  CHECK(surface.take_costs().drawings == 1);
}

// Decision S10 over the whole window, the map and the closed About dialog
// included: no text item, ours or a control's own, shows markup.
TEST_CASE("Every text in the main window is plain text") {
  mov::test::require_maplibre_provider();

  const mov::test::ScratchDir dir;
  mov::ui::CompositionRoot root{
      mov::app::AppServicesOptions::in_directory(dir.path()),
      mov::ui::NoMapboxCheck{}};
  const mov::test::QmlWarnings warnings{root.engine()};
  const QString style =
      QUrl::fromLocalFile(
          QString::fromStdString(
              mov::test::fixture("ui/background-style.json").generic_string()))
          .toString();
  const QQuickWindow* const window = &load_main_window(
      root, {{QStringLiteral("openFreeMapStyles"), every_basemap(style)}});
  wait_for_map(*window);
  const QStringList offenders =
      mov::test::non_plain_text_items(*window, *window);
  INFO(offenders.join(u'\n').toStdString());
  CHECK(offenders.isEmpty());
}

namespace {

/// The rows of the tile cache's `table` (MapLibre's offline schema), read
/// beside the map's own connection; -1 when the database cannot be read.
int cached_rows(const QString& database, const QString& table) {
  int rows = -1;
  {
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                QStringLiteral("tile-cache"));
    db.setDatabaseName(database);
    if (db.open()) {
      // The constructor runs the statement.
      QSqlQuery query{QStringLiteral("SELECT COUNT(*) FROM ") + table, db};
      if (query.isActive() and query.next()) {
        rows = query.value(0).toInt();
      }
    }
  }
  QSqlDatabase::removeDatabase(QStringLiteral("tile-cache"));
  return rows;
}

/// Stores a tile and a resource in the cache, as the map does when it
/// downloads one (no offline region holds them: ambient).
bool cache_a_tile(const QString& database) {
  bool stored = false;
  {
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                QStringLiteral("tile-cache"));
    db.setDatabaseName(database);
    db.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=5000"));
    if (db.open()) {
      // Each constructor runs its statement.
      const QSqlQuery tile{
          QStringLiteral(
              "INSERT INTO tiles (url_template, pixel_ratio, z, x, y, "
              "accessed) VALUES ('https://tiles.test/{z}/{x}/{y}.pbf', 1, "
              "5, 8, 12, 0)"),
          db};
      const QSqlQuery resource{
          QStringLiteral("INSERT INTO resources (url, kind, accessed) VALUES "
                         "('https://tiles.test/style.json', 1, 0)"),
          db};
      stored = tile.isActive() and resource.isActive();
    }
  }
  QSqlDatabase::removeDatabase(QStringLiteral("tile-cache"));
  return stored;
}

}  // namespace

// Decision 103: Settings › Map's Clear empties the running map's cache, the
// database the plugin opens from MapSettings' directory (maplibre.db), at
// once. The first Clear also makes the database MapLibre would make, so the
// rows go into MapLibre's own schema.
TEST_CASE("Settings' Clear empties the running map's tile cache",
          "[ui][tile_cache]") {
  mov::test::require_maplibre_provider();

  const mov::test::ScratchDir dir;
  mov::ui::CompositionRoot root{
      mov::app::AppServicesOptions::in_directory(dir.path()),
      mov::ui::NoMapboxCheck{}};
  const mov::test::QmlWarnings warnings{root.engine()};
  const QString style =
      QUrl::fromLocalFile(
          QString::fromStdString(
              mov::test::fixture("ui/background-style.json").generic_string()))
          .toString();
  const QQuickWindow* const window = &load_main_window(
      root, {{QStringLiteral("openFreeMapStyles"), every_basemap(style)}});
  wait_for_map(*window);

  mov::app::SettingsPage& page = *root.state().settingsPage();
  using Clear = mov::app::SettingsPage::TileCacheClear;
  const auto clear = [&page] {
    page.clearTileCache();
    CHECK(page.tileCacheClear() == Clear::Clearing);
    return mov::test::drive_until(
        [&page] { return page.tileCacheClear() != Clear::Clearing; }, 30s);
  };
  const QString database = mov::ui::maplibre_cache_database(
      root.state().mapSettings()->tileCacheDirectory());
  REQUIRE(clear());
  REQUIRE(page.tileCacheClear() == Clear::Cleared);
  REQUIRE(QFileInfo::exists(database));

  REQUIRE(cache_a_tile(database));
  REQUIRE(cached_rows(database, QStringLiteral("tiles")) == 1);
  REQUIRE(cached_rows(database, QStringLiteral("resources")) >= 1);
  REQUIRE(clear());
  CHECK(page.tileCacheClear() == Clear::Cleared);
  CHECK(cached_rows(database, QStringLiteral("tiles")) == 0);
  CHECK(cached_rows(database, QStringLiteral("resources")) == 0);
}

// Saves build/<preset>/tests/ui/screenshots/ for a human to look at:
// - main-window.png, drawer-closed.png: the light theme on a first run:
//   the shell's top row, the drawer closed (decision 104), the first-run
//   card;
// - drawer-open.png: the Data panel open, each network's counts in view;
// - main-window-dark.png, details-error.png: the dark theme once the card
//   is dismissed, a station selected whose fetch fails (Details' plain
//   message, its account collapsed) and a toast shown.
// It gates what the shots need: the window loads without a QML warning, the
// compiled-in station lists load into every layer (the providers'
// transport refuses every request) and the toast is posted. It does not
// gate the basemap: with the default (OpenFreeMap) style it waits up to
// 20 s for each shot's frames to settle, and offline the map stays empty.
TEST_CASE("Screenshots of the main window with the default basemap",
          "[screenshot]") {
  const mov::test::ScratchDir dir;
  auto options = mov::app::AppServicesOptions::in_directory(dir.path());
  options.transport = [] {
    return std::make_unique<mov::test::providers::FakeTransport>(
        [](const mov::test::providers::HttpRequest&) {
          return mov::test::providers::FakeResponse{
              .what = mov::fetch::TransportErrc::host_not_found};
        });
  };
  mov::ui::CompositionRoot root{std::move(options), mov::ui::NoMapboxCheck{}};
  const mov::test::QmlWarnings warnings{root.engine()};
  QQuickWindow& window = load_main_window(root);
  root.start_catalogs_when_shown(window);
  wait_for_map(window);
  mov::app::AppState& state = root.state();
  state.appearance()->setTheme(mov::app::Appearance::Theme::Light);
  // The three layers, counted in the map's settled view.
  const mov::app::StationLayers& layers = *state.stationLayers();
  REQUIRE(mov::test::drive_until(
      [&layers] {
        return layers.counts<mov::core::provider::Coops>().has_value() and
               layers.counts<mov::core::provider::Usgs>().has_value() and
               layers.counts<mov::core::provider::Ndbc>().has_value();
      },
      60s));
  if (not wait_for_settled_frames(window, 20s)) {
    WARN("The map was still changing after 20 s");
  }
  WARN("Screenshot: "
       << save_screenshot(window, "main-window.png").toStdString());
  WARN("Screenshot: "
       << save_screenshot(window, "drawer-closed.png").toStdString());
  state.sidePanel()->setOpen(true);
  if (not wait_for_settled_frames(window, 20s)) {
    WARN("The map was still changing after 20 s");
  }
  WARN("Screenshot: "
       << save_screenshot(window, "drawer-open.png").toStdString());
  state.sidePanel()->setOpen(false);

  state.appearance()->setTheme(mov::app::Appearance::Theme::Dark);
  state.firstRun()->dismiss();
  const auto grand_isle =
      mov::core::StationId<mov::core::provider::Coops>::make("8761724");
  REQUIRE(grand_isle.has_value());
  state.selection()->select(
      mov::view::CatalogRef<mov::core::provider::Coops>{.id = *grand_isle});
  if (std::optional<mov::app::Toast> toast = mov::app::refresh_toast(
          "USGS",
          mov::app::RefreshOutcome{mov::app::RefreshAccepted{
              .stations = 17204, .previous = 17198, .write_error = {}}})) {
    state.notifications()->post(*std::move(toast));
  } else {
    FAIL("no toast for an accepted refresh");
  }
  // The transport refuses every request: the fetch fails.
  REQUIRE(mov::test::drive_until(
      [&state] {
        return state.details()->kind() == mov::app::Details::Kind::Failed;
      },
      30s));
  CHECK(state.details()->messageTitle() ==
        QStringLiteral("Couldn't reach NOAA CO-OPS."));
  if (not wait_for_settled_frames(window, 20s)) {
    WARN("The map was still changing after 20 s");
  }
  WARN("Screenshot: "
       << save_screenshot(window, "main-window-dark.png").toStdString());
  WARN("Screenshot: "
       << save_screenshot(window, "details-error.png").toStdString());
}

namespace {

using mov::core::provider::Coops;

// Query::chooseRange's preset.
constexpr int last_3_days = 1;

[[nodiscard]] mov::view::StationRef coops(const char* id) {
  const auto made = mov::core::StationId<Coops>::make(id);
  REQUIRE(made.has_value());
  return mov::view::CatalogRef<Coops>{.id = *made};
}

[[nodiscard]] QObject* named(const QQuickWindow& window, const char* name) {
  auto* const found = window.findChild<QObject*>(QString::fromUtf8(name));
  INFO("no object named " << name);
  REQUIRE(found != nullptr);
  return found;
}

// Saves a shot once the frames have settled (at most 10 s: the map does
// not move between these shots, and offline it stays empty).
void shoot(QQuickWindow& window, const char* name,
           const std::chrono::milliseconds quiet = map_quiet) {
  if (not wait_for_settled_frames(window, 10s, quiet)) {
    WARN("The map was still changing after 10 s");
  }
  WARN("Screenshot: " << save_screenshot(window, name).toStdString());
}

// The application's window over fake providers, for pictures of the Details
// card. The station lists and the release check are refused, so the lists are
// the compiled-in ones; `answers` has the rest. Light, the first-run card
// dismissed.
class PictureRig {
 public:
  // Without `clock_start` the application has the machine's clock.
  explicit PictureRig(mov::test::providers::FakeTransport::Script answers,
                      std::optional<mov::core::Time> clock_start = std::nullopt)
      : root_{options(dir_.path(), std::move(answers), clock_start),
              mov::ui::NoMapboxCheck{}},
        window_{&load_main_window(root_)} {
    // The screen's own pointer, which Xvfb starts in the middle, enters the
    // window whenever that is resized under it. No window reaches this corner.
    QCursor::setPos(window_->screen()->geometry().bottomRight());
    root_.start_catalogs_when_shown(*window_);
    wait_for_map(*window_);
    set_theme(mov::app::Appearance::Theme::Light);
    state().firstRun()->dismiss();
    const mov::app::StationLayers& layers = *state().stationLayers();
    REQUIRE(mov::test::drive_until(
        [&layers] {
          return layers.layer<Coops>() and
                 layers.layer<mov::core::provider::Usgs>() and
                 layers.layer<mov::core::provider::Ndbc>();
        },
        60s));
  }

  [[nodiscard]] mov::app::AppState& state() { return root_.state(); }
  [[nodiscard]] QQuickWindow& window() { return *window_; }
  [[nodiscard]] QObject& tokens() {
    auto* const found = root_.engine().singletonInstance<QObject*>(
        "MetOceanViewer.Design", "Tokens");
    REQUIRE(found != nullptr);
    return *found;
  }
  void shoot(const char* name,
             const std::chrono::milliseconds quiet = map_quiet) {
    ::shoot(*window_, name, quiet);
  }

  // The crosshair at `fraction` of `surface`, for the next pictures. Plots
  // that still change their width take it away again: no pointer is on them.
  void point_at(mov::app::ChartSurface& surface, double fraction) {
    if (not wait_for_settled_frames(*window_, 10s, cards_quiet)) {
      WARN("The window was still changing after 10 s");
    }
    surface.setHover(fraction);
    REQUIRE(mov::test::drive_until([&] { return surface.cursor().shown; }, 5s));
  }

  // Makes an edit that starts a fetch, and waits for its data. The card shows
  // the old data until the fetch starts, a turn later.
  template <typename Edit>
  void fetch(Edit edit) {
    const mov::app::Details& details = *state().details();
    bool started = false;
    const auto watch = QObject::connect(
        &details, &mov::app::Details::stateChanged, &details, [&] {
          started =
              started or details.kind() == mov::app::Details::Kind::Loading;
        });
    edit();
    const bool ready = mov::test::drive_until(
        [&] {
          return started and details.kind() == mov::app::Details::Kind::Ready;
        },
        30s);
    QObject::disconnect(watch);
    INFO(QMetaEnum::fromType<mov::app::Details::Kind>().valueToKey(
             static_cast<quint64>(details.kind()))
         << ": " << details.messageTitle().toStdString());
    REQUIRE(ready);
  }
  void select(const mov::view::StationRef& station) {
    fetch([&] { state().selection()->select(station); });
  }
  void fetch_range(qint64 begin_ms, qint64 end_ms) {
    fetch([&] {
      REQUIRE(state().query()->setCustomRange(begin_ms, end_ms) ==
              mov::app::Query::RangeOutcome::Accepted);
    });
  }

  // The theme's basemap comes over the network, after the cards changed.
  void set_theme(mov::app::Appearance::Theme theme) {
    state().appearance()->setTheme(theme);
    const bool light = theme == mov::app::Appearance::Theme::Light;
    if (not mov::test::drive_until(
            [&] { return (map_lightness() > 0.5F) == light; }, 15s)) {
      WARN("The theme's basemap has not arrived");
    }
  }

 private:
  [[nodiscard]] static mov::app::AppServicesOptions options(
      const std::filesystem::path& dir,
      mov::test::providers::FakeTransport::Script answers,
      std::optional<mov::core::Time> clock_start) {
    using mov::test::providers::FakeResponse;
    using mov::test::providers::HttpRequest;
    auto made = mov::app::AppServicesOptions::in_directory(dir);
    made.clock_start = clock_start;
    made.transport = [answers = std::move(answers)] {
      return std::make_unique<
          mov::test::providers::FakeTransport>([answers](const HttpRequest& r)
                                                   -> FakeResponse {
        const QString url = r.url.toString();
        const bool refused =
            std::ranges::any_of(std::array{"mdapi", "monitoring-locations",
                                           "activestations", "github"},
                                [&url](const char* const part) {
                                  return url.contains(QLatin1String{part});
                                });
        return refused
                   ? FakeResponse{.what =
                                      mov::fetch::TransportErrc::host_not_found}
                   : answers(r);
      });
    };
    return made;
  }

  // The mean over the window's lower left, most of it map while Data is closed.
  [[nodiscard]] float map_lightness() {
    const QImage frame = window_->grabWindow();
    const QRect map{0, frame.height() / 2, frame.width() / 4,
                    frame.height() / 2};
    return frame.copy(map)
        .scaled(1, 1, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
        .pixelColor(0, 0)
        .lightnessF();
  }

  mov::test::ScratchDir dir_;
  mov::ui::CompositionRoot root_;
  mov::test::QmlWarnings warnings_{root_.engine()};
  QQuickWindow* window_;
};

}  // namespace

// Saves the open Data panel for review,
// each light and dark, at 1280 x 800 and in the smallest window (-small):
// - data-panel-*.png: every network's types on but the tide predictions;
// - data-panel-project-*.png: with a project layer, and a network whose
//   types are all off.
// On the default basemap (network), so hidden; run it by name:
//   build/<preset>/tests/ui/mov_ui_tests "[panel-screenshot]"
TEST_CASE("Screenshots of the open Data panel",
          "[.][screenshot][panel-screenshot]") {
  PictureRig rig{mov::test::providers::answer};
  mov::app::AppState& state = rig.state();
  QQuickWindow& window = rig.window();
  using Theme = mov::app::Appearance::Theme;
  const auto shoot_all = [&](const std::string& name) {
    for (const auto& [theme, word] :
         {std::pair{Theme::Light, "light"}, std::pair{Theme::Dark, "dark"}}) {
      rig.set_theme(theme);
      window.resize(1280, 800);
      rig.shoot((name + "-" + word + ".png").c_str());
      window.resize(960, 600);
      rig.shoot((name + "-small-" + word + ".png").c_str());
    }
    window.resize(1280, 800);
  };
  state.sidePanel()->setOpen(true);
  shoot_all("data-panel");

  state.addData()->addFiles({QUrl::fromLocalFile(QString::fromStdString(
      mov::test::fixture("io/imeds/msl_small.imeds").generic_string()))});
  REQUIRE(mov::test::drive_until(
      [&] { return state.projectLayers()->count() == 1; }, 30s));
  mov::app::NetworkTreeListModel& rows = *state.stationLayers()->network_tree();
  // NDBC's eye, over its two types.
  rows.setShown(rows.rowCount(QModelIndex{}) - 3, false);
  shoot_all("data-panel-project");
}

// Saves the Details card of a run's current and of its wind, whose components
// are off at first, for review: speed-{current,wind}-*.png, each light and
// dark, at 1280 x 800 and in the smallest window (-small); and the current
// with a component switched on (speed-component.png). The run is of September
// 2004, in a zone that has another name in winter. By hand:
//   build/<preset>/tests/ui/mov_ui_tests "[speed-screenshot]"
TEST_CASE("Screenshots of a run's speeds",
          "[.][screenshot][speed-screenshot]") {
  using mov::core::Quantity;
  using Theme = mov::app::Appearance::Theme;
  // Two components over five days, an hour apart; `size` in m/s.
  const auto run = [](Quantity u, Quantity v, double size) {
    const auto hour = std::views::iota(0, 5 * 24);
    const auto component = [&](Quantity q, double turn) {
      return mov::core::Variable{
          .meta = mov::core::SeriesMeta::make(
              {.quantity = q, .unit = mov::core::SpeedUnit::meter_per_second}),
          .per_station = {mov::core::to_vector(
              hour | std::views::transform([size, turn](int h) {
                const double t = h;
                const double grown =
                    size * std::exp(-std::pow(t - 70, 2) / 900);
                return mov::core::finite_or_missing(
                    (0.2 * size + grown) * std::sin((t / 12.42) + turn));
              }))}};
    };
    const mov::core::Time first{
        std::chrono::sys_days{std::chrono::year{2004} / 9 / 13}};
    auto table = mov::core::StationTable::make(
        {component(u, 0.0), component(v, 1.2)},
        {mov::core::to_vector(hour | std::views::transform([first](int h) {
                                return first + (h * 1h);
                              }))},
        {{.station = {.id = mov::core::StationKey::make("Perdido Pass").value(),
                      .name = {},
                      .location =
                          mov::core::Location::make({.lat = 30.3, .lon = -87.5})
                              .value(),
                      .native = {},
                      .source = {}},
          .axis = 0}});
    REQUIRE(table);
    return std::make_shared<const mov::core::StationTable>(*std::move(table));
  };

  PictureRig rig{mov::test::providers::answer};
  mov::app::AppState& state = rig.state();
  mov::app::DisplaySetting& display = *state.displaySetting();
  const QString denver = QStringLiteral("America/Denver");
  REQUIRE(mov::test::drive_until(
      [&] { return display.zoneNames().contains(denver); }, 30s));
  display.chooseZone(static_cast<int>(display.zoneNames().indexOf(denver)));
  const auto shoot_all = [&](const std::string& name) {
    for (const auto& [theme, word] :
         {std::pair{Theme::Light, "light"}, std::pair{Theme::Dark, "dark"}}) {
      rig.set_theme(theme);
      rig.window().resize(1280, 800);
      rig.shoot((name + "-" + word + ".png").c_str());
      rig.window().resize(960, 600);
      rig.shoot((name + "-small-" + word + ".png").c_str());
    }
    rig.set_theme(Theme::Light);
    rig.window().resize(1280, 800);
  };
  const auto show = [&](const std::shared_ptr<const mov::core::StationTable>& t,
                        const char* file) {
    const mov::view::LayerId layer = mov::test::app::add_table(
        *state.projectLayers(), t, QString::fromLatin1(file));
    state.selection()->select(
        mov::view::ProjectStationRef{.layer = layer, .station = 0});
    REQUIRE(mov::test::drive_until([&] { return state.details()->has_chart(); },
                                   30s));
  };
  show(run(Quantity::wind_u, Quantity::wind_v, 38.0), "fort.72.nc");
  shoot_all("speed-wind");
  show(run(Quantity::current_u, Quantity::current_v, 1.1), "fort.62.nc");
  REQUIRE(mov::test::drive_until(
      [&] {
        return state.details()->seriesTitle() ==
               QStringLiteral("Current speed");
      },
      30s));
  shoot_all("speed-current");
  state.details()->chart()->setVisible(1, true);
  rig.shoot("speed-component.png");
}

// Frames of the Data panel and of the session menu as they open and close
// (docs/gui-design.md §6.7), at the start, about the middle and the end:
// motion-{panel,menu}-{opening,closing}-{0,1,2}.png. For the review of their
// look; by hand:
//   build/<preset>/tests/ui/mov_ui_tests "[motion-frames]"
TEST_CASE("Frames of the Data panel and a menu in motion",
          "[.][screenshot][motion-frames]") {
  mov::test::ManualAnimation clock;  // before the window, whose clock it is
  PictureRig rig{mov::test::providers::answer};
  QQuickWindow& window = rig.window();
  rig.set_theme(mov::app::Appearance::Theme::Dark);
  rig.shoot("motion-warm-up.png");
  REQUIRE(window.setProperty("motion", true));
  // `change` starts it; `amount` goes from 0 to 1 as it comes in.
  const auto frames = [&](const std::string& name, const auto& change,
                          const auto& amount) {
    const auto shoot_now = [&](const char* moment) {
      save_screenshot(window,
                      ("motion-" + name + "-" + moment + ".png").c_str());
    };
    change();
    shoot_now("0");
    const bool coming = amount() < 0.5;
    REQUIRE(clock.pass_until(
        [&] { return coming ? amount() >= 0.6 : amount() <= 0.4; }));
    shoot_now("1");
    // The page's fade ends after the card's growth.
    clock.pass(600ms);
    REQUIRE(amount() == (coming ? 1.0 : 0.0));
    static_cast<void>(wait_for_settled_frames(window, 10s, 300ms));
    shoot_now("2");
  };
  mov::app::SidePanelState& panel = *rig.state().sidePanel();
  const QObject& drawer =
      *named(window, "drawer")->property("motion").value<QObject*>();
  const auto growth = [&] { return drawer.property("growth").toDouble(); };
  frames("panel-opening", [&] { panel.setOpen(true); }, growth);
  frames("panel-closing", [&] { panel.setOpen(false); }, growth);

  QObject& menu = *named(window, "brandMenu");
  const auto toggle = [&] {
    REQUIRE(QMetaObject::invokeMethod(&menu, "toggle"));
  };
  frames("menu-opening", toggle, [&] {
    return menu.property("motion")
        .value<QObject*>()
        ->property("arrived")
        .toDouble();
  });
  frames("menu-closing", toggle, [&] {
    const auto* const picture = menu.property("motion")
                                    .value<QObject*>()
                                    ->property("picture")
                                    .value<QObject*>();
    return picture == nullptr ? 0.0 : picture->property("remaining").toDouble();
  });

  // A card over the map, and a dialog.
  const auto leaving = [&] {
    const auto* const picture =
        window.findChild<QObject*>(QStringLiteral("leaving"));
    return picture == nullptr ? 0.0 : picture->property("remaining").toDouble();
  };
  const QObject& details = *named(window, "detailsFrame");
  frames(
      "details-opening",
      [&] { rig.state().selection()->select(coops("8729840")); },
      [&] { return details.property("opacity").toDouble(); });
  QObject& expanded = *named(window, "expandedChart");
  frames(
      "chart-opening",
      [&] { REQUIRE(QMetaObject::invokeMethod(&expanded, "open")); },
      [&] {
        return expanded.property("motion")
            .value<QObject*>()
            ->property("arrived")
            .toDouble();
      });
  frames(
      "chart-closing",
      [&] { REQUIRE(QMetaObject::invokeMethod(&expanded, "close")); }, leaving);
  frames("details-closing", [&] { rig.state().selection()->clear(); }, leaving);
  const auto message = [](const char* title) {
    return mov::app::Toast{
        .kind = mov::app::Toast::Kind::success,
        .message = {.title = QString::fromLatin1(title),
                    .body = QStringLiteral("Beside another."),
                    .details = {}},
        .origin = std::nullopt};
  };
  mov::app::NotificationListModel& toasts = *rig.state().notifications();
  toasts.post(message("The first"));
  clock.pass(300ms);
  const QQuickItem& area =
      *qobject_cast<QQuickItem*>(named(window, "toastArea"));
  frames(
      "toast-opening", [&] { toasts.post(message("The second")); },
      [&] {
        const QList<QQuickItem*> items = area.childItems();
        return (*std::ranges::find(items,
                                   QVariant{QStringLiteral("The second")},
                                   [](const QQuickItem* item) {
                                     return item->property("title");
                                   }))
            ->opacity();
      });
  frames("toast-closing", [&] { toasts.dismiss(1); }, leaving);
  QObject& settings = *named(window, "settingsDialog");
  frames(
      "dialog-opening",
      [&] { REQUIRE(QMetaObject::invokeMethod(&settings, "open")); },
      [&] {
        return settings.property("motion")
            .value<QObject*>()
            ->property("arrived")
            .toDouble();
      });
  frames(
      "dialog-closing",
      [&] { REQUIRE(QMetaObject::invokeMethod(&settings, "close")); }, leaving);
}

// Main.qml's rule for Tokens.motion (docs/gui-design.md §6.7, decision 147):
// a GPU, and no Reduce motion. The renderer is this machine's.
TEST_CASE("The main window moves on a GPU, unless the user reduces motion",
          "[ui][motion]") {
  const mov::test::ScratchDir dir;
  mov::ui::CompositionRoot root{
      mov::app::AppServicesOptions::in_directory(dir.path()),
      mov::ui::NoMapboxCheck{}};
  const mov::test::QmlWarnings warnings{root.engine()};
  const auto loaded = root.load_main_window(
      {{QStringLiteral("openFreeMapStyles"),
        every_basemap(QUrl::fromLocalFile(
                          QString::fromStdString(
                              mov::test::fixture("ui/background-style.json")
                                  .generic_string()))
                          .toString())}});
  REQUIRE(loaded.has_value());
  QQuickWindow& window = **loaded;
  const QObject* const tokens = root.engine().singletonInstance<QObject*>(
      "MetOceanViewer.Design", "Tokens");
  REQUIRE(tokens != nullptr);
  const auto moves = [&] { return tokens->property("motion").toBool(); };
  // Not before the renderer is known.
  CHECK_FALSE(moves());
  int frames = 0;
  QObject::connect(&window, &QQuickWindow::afterAnimating, &window,
                   [&frames] { ++frames; });
  REQUIRE(mov::test::drive_until([&] { return frames > 1; }, 10s));
  CHECK(window.property("rendersOnGpu").toBool() ==
        mov::view::renders_on_gpu(mov::ui::renderer_facts(window)));

  REQUIRE(window.setProperty("rendersOnGpu", true));
  CHECK(moves());
  root.state().appearance()->setReduceMotion(true);
  CHECK_FALSE(moves());
  root.state().appearance()->setReduceMotion(false);
  CHECK(moves());
  REQUIRE(window.setProperty("rendersOnGpu", false));
  CHECK_FALSE(moves());
}

// Saves, beside main-window.png, the station search and the favorite stars
// (docs/gui-design.md §4.8), light unless named dark:
// - search-empty.png: the empty field focused: favorites, then recents;
// - search-typed.png, search-typed-dark.png: "grand" typed: the favorites
//   that match, then the other matches, outline and filled stars;
// - search-starred.png: after a click on the keys' row's star: the station
//   moved into Favorites, filled, the highlight still on it;
// - details-star-off.png, details-star-on.png: the Details header's star.
// The default basemap, as for main-window.png; the providers' transport
// refuses every request, so the station lists are the compiled-in ones.
TEST_CASE("Screenshots of the station search and the favorite stars",
          "[screenshot]") {
  const mov::test::ScratchDir dir;
  auto options = mov::app::AppServicesOptions::in_directory(dir.path());
  options.transport = [] {
    return std::make_unique<mov::test::providers::FakeTransport>(
        [](const mov::test::providers::HttpRequest&) {
          return mov::test::providers::FakeResponse{
              .what = mov::fetch::TransportErrc::host_not_found};
        });
  };
  mov::ui::CompositionRoot root{std::move(options), mov::ui::NoMapboxCheck{}};
  const mov::test::QmlWarnings warnings{root.engine()};
  QQuickWindow& window = load_main_window(root);
  root.start_catalogs_when_shown(window);
  wait_for_map(window);
  mov::app::AppState& state = root.state();
  state.appearance()->setTheme(mov::app::Appearance::Theme::Light);
  state.firstRun()->dismiss();
  const mov::app::StationLayers& layers = *state.stationLayers();
  REQUIRE(mov::test::drive_until(
      [&layers] {
        return layers.layer<Coops>() and
               layers.layer<mov::core::provider::Usgs>() and
               layers.layer<mov::core::provider::Ndbc>();
      },
      60s));

  // Favorites: Grand Isle, Pensacola and The Battery; recents: Dauphin
  // Island, then Pensacola.
  for (const char* id : {"8761724", "8729840", "8518750"}) {
    state.favorites()->toggle(coops(id));
  }
  state.selection()->select(coops("8729840"));
  state.selection()->select(coops("8735180"));
  state.selection()->clear();

  auto* const field = qobject_cast<QQuickItem*>(named(window, "searchField"));
  auto* const panel = qobject_cast<QQuickItem*>(named(window, "searchPanel"));
  QObject* const list = named(window, "searchList");
  REQUIRE(field != nullptr);
  REQUIRE(panel != nullptr);
  window.requestActivate();
  field->forceActiveFocus();
  REQUIRE(mov::test::drive_until([&] { return panel->isVisible(); }, 5s));
  shoot(window, "search-empty.png");

  REQUIRE(field->setProperty("text", QStringLiteral("grand")));
  const mov::app::StationListModel& rows = *state.stationSearch()->rows();
  REQUIRE(rows.count(mov::app::StationListModel::Section::Favorites) >= 1);
  REQUIRE(rows.count(mov::app::StationListModel::Section::Results) >= 1);
  // The keys on the first other match.
  const auto first_result = static_cast<int>(
      rows.count(mov::app::StationListModel::Section::Favorites));
  REQUIRE(list->setProperty("currentIndex", first_result));
  shoot(window, "search-typed.png", cards_quiet);
  state.appearance()->setTheme(mov::app::Appearance::Theme::Dark);
  shoot(window, "search-typed-dark.png");
  state.appearance()->setTheme(mov::app::Appearance::Theme::Light);

  // A click on the keys' row's star.
  QQuickItem* row = nullptr;
  REQUIRE(QMetaObject::invokeMethod(list, "itemAtIndex",
                                    Q_RETURN_ARG(QQuickItem*, row),
                                    Q_ARG(int, first_result)));
  REQUIRE(row != nullptr);
  const QString starred = row->property("stationId").toString();
  auto* const star = row->findChild<QQuickItem*>(QStringLiteral("rowStar"));
  REQUIRE(star != nullptr);
  REQUIRE(QMetaObject::invokeMethod(star, "click"));
  REQUIRE(field->hasActiveFocus());
  const int current = list->property("currentIndex").toInt();
  const mov::app::StationRow& now =
      rows.rows().at(static_cast<std::size_t>(current));
  CHECK(now.id == starred);
  CHECK(now.section == mov::app::StationListModel::Section::Favorites);
  shoot(window, "search-starred.png");

  // The Details header: a station that is not a favorite, then is.
  field->setProperty("text", QString{});
  qobject_cast<QQuickItem*>(named(window, "mapView"))->forceActiveFocus();
  REQUIRE(mov::test::drive_until([&] { return not panel->isVisible(); }, 5s));
  state.selection()->select(coops("8735180"));
  REQUIRE_FALSE(state.favorites()->selectedIsFavorite());
  shoot(window, "details-star-off.png");
  state.favorites()->toggleSelected();
  REQUIRE(state.favorites()->selectedIsFavorite());
  shoot(window, "details-star-on.png", cards_quiet);
}

// Saves, beside main-window.png, the Details bar (decisions 118 to 120;
// docs/gui-design.md §4.7), light unless named dark:
// - details-bar-coops.png: Pensacola's data under Parameter, Datum and
//   Range;
// - details-bar-dark.png: the same in the dark theme;
// - details-range.png: the Range popover, its presets and calendar;
// - details-bar-custom.png, details-bar-future.png: a Custom range before
//   now and one past it (decision 121), and details-range-future.png: the
//   popover on that one;
// - details-data-tab.png, details-data-tab-dark.png: the Data panel open
//   beside the card;
// - details-units-menu.png: the units quick menu on the chart's units line;
// - details-parameter-usgs.png: a USGS site's Parameter menu, filtered;
// - settings-units.png: Settings at Units & time;
// - details-bar-small.png: the smallest window (Tokens.windowMinimum*).
// The providers' data requests are answered by the test answers (CO-OPS
// hourly, as the API does past now; three values from the others); the station
// lists and the release check are refused, so the lists are the compiled-in
// ones.
TEST_CASE("Screenshots of the Details bar", "[screenshot]") {
  PictureRig rig{[](const mov::test::providers::HttpRequest& r) {
    return mov::test::providers::is_coops(r)
               ? mov::test::providers::coops_answer_until(
                     r, std::chrono::floor<std::chrono::milliseconds>(
                            std::chrono::system_clock::now()))
               : mov::test::providers::answer(r);
  }};
  mov::app::AppState& state = rig.state();
  QQuickWindow& window = rig.window();
  const auto open = [&window](const char* parent, const char* popup) {
    auto* const found =
        named(window, parent)->findChild<QObject*>(QString::fromUtf8(popup));
    REQUIRE(found != nullptr);
    REQUIRE(QMetaObject::invokeMethod(found, "open"));
    REQUIRE(mov::test::drive_until(
        [found] { return found->property("opened").toBool(); }, 5s));
    return found;
  };
  const auto close = [](QObject* popup) {
    REQUIRE(QMetaObject::invokeMethod(popup, "close"));
    REQUIRE(mov::test::drive_until(
        [popup] { return not popup->property("visible").toBool(); }, 5s));
  };

  rig.select(coops("8729840"));
  shoot(window, "details-bar-coops.png");
  state.appearance()->setTheme(mov::app::Appearance::Theme::Dark);
  shoot(window, "details-bar-dark.png");
  state.appearance()->setTheme(mov::app::Appearance::Theme::Light);

  QObject* const range = open("rangeField", "rangePopover");
  shoot(window, "details-range.png");
  close(range);

  // A Custom range before now, then one past it: both a week.
  const qint64 now = QDateTime::currentMSecsSinceEpoch();
  constexpr qint64 day = 86'400'000;
  rig.fetch_range(now - 10 * day, now - 3 * day);
  shoot(window, "details-bar-custom.png", cards_quiet);
  rig.fetch_range(now - 2 * day, now + 5 * day);
  shoot(window, "details-bar-future.png", cards_quiet);
  REQUIRE(open("rangeField", "rangePopover") == range);
  shoot(window, "details-range-future.png", cards_quiet);
  close(range);
  rig.fetch([&] { state.query()->chooseRange(last_3_days); });

  // The Data panel beside the card.
  state.sidePanel()->setOpen(true);
  shoot(window, "details-data-tab.png");
  state.appearance()->setTheme(mov::app::Appearance::Theme::Dark);
  shoot(window, "details-data-tab-dark.png");
  state.appearance()->setTheme(mov::app::Appearance::Theme::Light);
  state.sidePanel()->setOpen(false);

  QObject* const units = open("unitsButton", "unitsMenu");
  shoot(window, "details-units-menu.png");
  close(units);

  const auto river =
      mov::core::StationId<mov::core::provider::Usgs>::make("USGS-01646500");
  REQUIRE(river.has_value());
  state.selection()->select(
      mov::view::CatalogRef<mov::core::provider::Usgs>{.id = *river});
  REQUIRE(mov::test::drive_until(
      [&state] { return not state.query()->seriesPending(); }, 30s));
  QObject* const parameters = open("parameterField", "menuFieldPopup");
  auto* const filter =
      named(window, "parameterField")
          ->findChild<QQuickItem*>(QStringLiteral("menuFieldFilter"));
  REQUIRE(filter != nullptr);
  REQUIRE(filter->setProperty("text", QStringLiteral("temp")));
  state.query()->productMenu()->setFilter(QStringLiteral("temp"));
  shoot(window, "details-parameter-usgs.png");
  close(parameters);

  QObject* const settings = named(window, "settingsDialog");
  REQUIRE(QMetaObject::invokeMethod(settings, "openAt",
                                    Q_ARG(QString, QStringLiteral("units"))));
  REQUIRE(mov::test::drive_until(
      [settings] { return settings->property("opened").toBool(); }, 5s));
  shoot(window, "settings-units.png", cards_quiet);
  close(settings);

  rig.select(coops("8729840"));
  window.resize(960, 600);
  shoot(window, "details-bar-small.png");
}

// Saves the Details panel's chart in the whole window over recorded data
// (recorded_answers.hpp; docs/chart-design.md §7.0's drawings), beside
// main-window.png. The application's clock stands on the recorded days, so the
// pictures are the same in every run but for the basemap. Of the gauge at
// Pensacola:
// - chart-gauge-{light,dark,contrast,contrast-dark}.png: its water level with
//   its prediction, three days;
// - chart-crosshair-{light,dark}.png: the pointer on it;
//   chart-zoomed-{light,dark}.png: zoomed, with the pill;
//   chart-zoomed-crosshair.png: both;
//   chart-focus.png: the keyboard on it, with its ring;
// - chart-small.png, chart-small-scrolled.png: the smallest window;
// - chart-residual-{light,dark}.png: its residual shown too, in a window high
//   enough for both panes; chart-residual-alone.png: only that one;
// - chart-future-{light,dark}.png: a week that ends after now;
//   chart-future-crosshair.png: the pointer after now;
//   chart-future-zoomed.png: now on the time axis.
TEST_CASE("Screenshots of the chart", "[screenshot][chart_window]") {
  PictureRig rig{mov::test::ui::RecordedAnswers{}, mov::test::ui::gauge_time};
  mov::app::AppState& state = rig.state();
  QQuickWindow& window = rig.window();
  using Theme = mov::app::Appearance::Theme;

  // The range of the approved drawings.
  state.query()->chooseRange(last_3_days);
  rig.select(coops("8729840"));
  rig.shoot("chart-gauge-light.png");
  rig.set_theme(Theme::Dark);
  rig.shoot("chart-gauge-dark.png");
  REQUIRE(rig.tokens().setProperty("highContrast", true));
  rig.shoot("chart-gauge-contrast-dark.png", cards_quiet);
  rig.set_theme(Theme::Light);
  rig.shoot("chart-gauge-contrast.png");
  REQUIRE(rig.tokens().setProperty("highContrast", false));

  // The hand on the chart: the crosshair, zoomed, and both.
  mov::app::Chart& chart = *state.details()->chart();
  rig.point_at(*chart.panel(), 0.72);
  rig.shoot("chart-crosshair-light.png", cards_quiet);
  rig.set_theme(Theme::Dark);
  rig.shoot("chart-crosshair-dark.png");
  chart.panel()->clearHover();
  chart.zoomAt(0.7, 0.3);
  rig.shoot("chart-zoomed-dark.png", cards_quiet);
  rig.set_theme(Theme::Light);
  rig.shoot("chart-zoomed-light.png");
  rig.point_at(*chart.panel(), 0.45);
  rig.shoot("chart-zoomed-crosshair.png", cards_quiet);
  chart.panel()->clearHover();
  chart.resetZoom();
  auto* const focused =
      qobject_cast<QQuickItem*>(named(window, "detailsChart"));
  REQUIRE(focused != nullptr);
  focused->forceActiveFocus(Qt::TabFocusReason);
  chart.panel()->stepCursor(1);
  rig.shoot("chart-focus.png", cards_quiet);
  REQUIRE(chart.panel()->clearKeyedCursor());

  window.resize(960, 600);
  rig.shoot("chart-small.png");
  QQuickItem* scrolled =
      qobject_cast<QQuickItem*>(named(window, "detailsChart"));
  while (scrolled != nullptr and not scrolled->inherits("QQuickFlickable")) {
    scrolled = scrolled->parentItem();
  }
  REQUIRE(scrolled != nullptr);
  REQUIRE(scrolled->setProperty(
      "contentY",
      scrolled->property("contentHeight").toDouble() - scrolled->height()));
  rig.shoot("chart-small-scrolled.png", cards_quiet);

  window.resize(1280, 1000);
  mov::app::SeriesListModel& series = *state.details()->series();
  REQUIRE(series.rowCount({}) == 3);
  series.setVisible(2, true);
  rig.shoot("chart-residual-light.png");
  rig.set_theme(Theme::Dark);
  rig.shoot("chart-residual-dark.png");
  rig.set_theme(Theme::Light);
  series.setVisible(0, false);
  series.setVisible(1, false);
  rig.shoot("chart-residual-alone.png");
  series.setVisible(0, true);
  series.setVisible(1, true);

  const qint64 now = mov::test::ui::gauge_time.time_since_epoch() /
                     std::chrono::milliseconds{1};
  constexpr qint64 day = 86'400'000;
  rig.fetch_range(now - 3 * day, now + 4 * day);
  rig.shoot("chart-future-light.png", cards_quiet);
  rig.set_theme(Theme::Dark);
  rig.shoot("chart-future-dark.png");
  rig.point_at(*chart.panel(), 0.6);
  rig.shoot("chart-future-crosshair.png", cards_quiet);
  chart.panel()->clearHover();
  chart.zoomAt(0.43, 0.3);
  rig.shoot("chart-future-zoomed.png", cards_quiet);
  rig.set_theme(Theme::Light);
}

namespace {

// What the gauge at Pensacola does while the pictures of a run are taken.
enum class GaugeDoes : std::uint8_t { answers, hangs, refuses, stops };

// Its water level and its prediction over the days of run_of_five_days, every
// six minutes: a surge a little lower and later than the run's, on its tide.
// One that `stops` measures nothing after 50 hours, while the water still
// rises.
[[nodiscard]] mov::test::providers::FakeResponse gauge_beside_run(
    const mov::test::providers::HttpRequest& r, bool stops = false) {
  if (not mov::test::providers::is_coops(r)) {
    return mov::test::providers::answer(r);
  }
  const bool predictions =
      QUrlQuery{r.url}.queryItemValue(QStringLiteral("product")) ==
      QStringLiteral("predictions");
  const auto start = std::chrono::sys_days{std::chrono::year{2020} / 9 / 14};
  QStringList rows;
  std::ranges::transform(
      std::views::iota(0, stops and not predictions ? 501 : 1201),
      std::back_inserter(rows), [&](int step) {
        const double t = step / 10.0;
        const double tide = 0.33 * std::sin(2.0 * std::numbers::pi * t / 12.42);
        const double surge = 1.45 * std::exp(-std::pow((t - 56.0) / 17.0, 2)) +
                             0.04 * std::sin(t * 2.9);
        const std::string at = std::format(
            "{:%Y-%m-%d %H:%M}",
            std::chrono::sys_time<std::chrono::minutes>{start} + step * 6min);
        return QStringLiteral(R"({"t":"%1","v":"%2"%3})")
            .arg(QString::fromStdString(at))
            .arg(predictions ? tide : tide + surge, 0, 'f', 3)
            .arg(predictions
                     ? QString{}
                     : QStringLiteral(R"(,"s":"0","f":"0,0,0,0","q":"v")"));
      });
  const QString body =
      predictions
          ? QStringLiteral(R"({"predictions":[%1]})")
          : QStringLiteral(R"({"metadata":{"id":"8729840"},"data":[%1]})");
  return mov::test::providers::json(
      body.arg(rows.join(QLatin1Char(','))).toUtf8());
}

// The gauge as `does` has it at each request.
[[nodiscard]] mov::test::providers::FakeTransport::Script gauge_that(
    std::shared_ptr<const GaugeDoes> does) {
  return [does = std::move(does)](const mov::test::providers::HttpRequest& r) {
    auto response = gauge_beside_run(r, *does == GaugeDoes::stops);
    if (*does == GaugeDoes::hangs) {
      response.when = mov::test::providers::Hang{};
    }
    return *does == GaugeDoes::refuses
               ? mov::test::providers::json(
                     mov::test::providers::bytes_of(
                         "io/coops/error_datum_not_at_station.json"),
                     400)
               : response;
  };
}

// `table` as the model run `name`.
mov::view::LayerId add_model_run(
    mov::app::AppState& state,
    std::shared_ptr<const mov::core::StationTable> table, const char* name) {
  mov::app::ProjectLayerListModel& projects = *state.projectLayers();
  const mov::view::LayerId layer = mov::test::app::add_table(
      projects, std::move(table), QString::fromLatin1(name));
  projects.setModel(projects.rowCount({}) - 1, true);
  return layer;
}

// Saves `name`-light.png and `name`-dark.png.
void shoot_both(PictureRig& rig, const std::string& name) {
  using Theme = mov::app::Appearance::Theme;
  rig.shoot((name + "-light.png").c_str());
  rig.set_theme(Theme::Dark);
  rig.shoot((name + "-dark.png").c_str());
  rig.set_theme(Theme::Light);
}

// Runs the loop until `count` lines are on the chart, and what is compared of
// them has its numbers.
[[nodiscard]] bool wait_for_lines(mov::app::AppState& state,
                                  std::size_t count) {
  mov::app::Details& details = *state.details();
  return mov::test::drive_until(
      [&] {
        return details.kind() == mov::app::Details::Kind::Ready and
               details.chart()->content().series().size() == count and
               not details.refreshing() and
               state.comparisonCard()->is_settled();
      },
      30s);
}

// The five days of the run at Pensacola.
void fetch_days_of_run(PictureRig& rig) {
  const mov::core::TimeRange days = mov::test::app::five_days();
  rig.fetch_range(days.begin().time_since_epoch().count(),
                  days.end().time_since_epoch().count());
}

}  // namespace

// Saves, as above, a run's station with what stands beside it, in light and
// dark:
// - run-gauge-{light,dark}.png: its gauge, on one datum;
// - run-waiting-{light,dark}.png: that gauge's data are on their way;
// - run-alone-{light,dark}.png: no gauge is near;
// - run-failed-{light,dark}.png: the gauge's request failed;
// - gauge-runs-{light,dark}.png: the gauge selected, with two runs beside it.
TEST_CASE("Screenshots of a run beside its gauge", "[screenshot][run_window]") {
  auto does = std::make_shared<GaugeDoes>(GaugeDoes::hangs);
  PictureRig rig{gauge_that(does), mov::test::ui::gauge_time};
  mov::app::AppState& state = rig.state();
  const mov::app::Details& details = *state.details();
  const auto add_run = [&state](auto table, const char* name) {
    return add_model_run(state, std::move(table), name);
  };
  const auto both = [&rig](const std::string& name) { shoot_both(rig, name); };
  const auto lines = [&state](std::size_t count) {
    return wait_for_lines(state, count);
  };
  rig.window().resize(1280, 1000);

  const mov::view::LayerId fine =
      add_run(mov::test::app::run_of_five_days(), "Fine mesh");
  const mov::view::StationRef station =
      mov::view::ProjectStationRef{.layer = fine, .station = 0};
  rig.select(station);
  CHECK(details.refreshing());
  both("run-waiting");
  state.details()->cancel();
  *does = GaugeDoes::refuses;
  state.details()->refresh();
  REQUIRE(lines(1));
  both("run-failed");
  *does = GaugeDoes::answers;
  state.details()->refresh();
  REQUIRE(lines(4));
  both("run-gauge");

  const mov::view::LayerId far =
      add_run(mov::test::app::run_of_five_days(
                  0.0, 0.0, {.name = "Mid Gulf", .lat = 26.0, .lon = -93.5}),
              "Gulf mesh");
  rig.select(mov::view::ProjectStationRef{.layer = far, .station = 0});
  REQUIRE(lines(1));
  both("run-alone");

  static_cast<void>(
      add_run(mov::test::app::run_of_five_days(2.0, 0.2), "Shifted mesh"));
  rig.select(coops("8729840"));
  fetch_days_of_run(rig);
  REQUIRE(lines(5));
  both("gauge-runs");
}

// Saves, as above, the comparison of two runs with their gauge, which stops
// before their highest values:
// - comparison-stops-{light,dark}.png: Details, with what that leaves open;
// - comparison-small.png: the same in the smallest window;
// - comparison-measures-{light,dark}.png: "All measures";
// - comparison-pairs-{light,dark}.png: the gauges to choose from;
// - comparison-window-{light,dark}.png: the expanded chart, its statistics
//   those of the window.
TEST_CASE("Screenshots of the model comparison", "[screenshot][run_window]") {
  PictureRig rig{gauge_that(std::make_shared<GaugeDoes>(GaugeDoes::stops)),
                 mov::test::ui::gauge_time};
  mov::app::AppState& state = rig.state();
  QQuickWindow& window = rig.window();
  window.resize(1280, 1000);
  static_cast<void>(
      add_model_run(state, mov::test::app::run_of_five_days(), "Fine mesh"));
  static_cast<void>(add_model_run(
      state, mov::test::app::run_of_five_days(2.0, -0.3), "Coarse mesh"));
  rig.select(coops("8729840"));
  fetch_days_of_run(rig);
  REQUIRE(wait_for_lines(state, 5));
  CHECK_FALSE(state.comparisonCard()->note().isEmpty());
  shoot_both(rig, "comparison-stops");

  window.resize(960, 600);
  rig.shoot("comparison-small.png");
  // The table and the whole chart, with its time axis, are in the card.
  auto* const chart = qobject_cast<QQuickItem*>(named(window, "detailsChart"));
  auto* const block =
      qobject_cast<QQuickItem*>(named(window, "comparisonBlock"));
  auto* const card = qobject_cast<QQuickItem*>(named(window, "detailsFrame"));
  REQUIRE((chart != nullptr and block != nullptr and card != nullptr));
  CHECK(block->property("low").toBool());
  CHECK(chart->mapToItem(card, QPointF{0.0, chart->height()}).y() <=
        card->height());
  CHECK(block->mapToItem(card, QPointF{0.0, 0.0}).y() >= 0.0);
  window.resize(1280, 1000);

  QObject& measures = *named(window, "measuresDialog");
  REQUIRE(QMetaObject::invokeMethod(&measures, "open"));
  REQUIRE(mov::test::wait_until_opened(measures));
  shoot_both(rig, "comparison-measures");
  REQUIRE(QMetaObject::invokeMethod(&measures, "close"));
  REQUIRE(mov::test::wait_until_closed(measures));

  QObject& pairs = *named(window, "pairPopover");
  REQUIRE(QMetaObject::invokeMethod(&pairs, "open"));
  REQUIRE(mov::test::wait_until_opened(pairs));
  shoot_both(rig, "comparison-pairs");
  REQUIRE(QMetaObject::invokeMethod(&pairs, "close"));
  REQUIRE(mov::test::wait_until_closed(pairs));

  QObject& expanded = *named(window, "expandedChart");
  REQUIRE(QMetaObject::invokeMethod(&expanded, "open"));
  REQUIRE(mov::test::wait_until_opened(expanded));
  state.comparisonCard()->setOfWindow(true);
  state.details()->chart()->zoomAt(0.3, 0.4);
  REQUIRE(mov::test::drive_until(
      [&state] { return not state.comparisonCard()->timeText().isEmpty(); },
      5s));
  REQUIRE(wait_for_lines(state, 5));
  shoot_both(rig, "comparison-window");
}

namespace {

// The gauges that the pictures of "Compare all stations" have, by ID, in
// the catalog that the main window starts with.
constexpr std::array<const char*, 13> compared_gauges{
    "8729840", "8735180", "8761724", "8771341", "8729108", "8726520", "8724580",
    "8770570", "8747437", "8729210", "8728690", "8727520", "8725110"};

// The storm of gauge_beside_run, at each gauge by its own height and delay, one
// of which stops, one has no data and one fails.
[[nodiscard]] mov::test::providers::FakeResponse gauges_of_the_gulf(
    const mov::test::providers::HttpRequest& r) {
  const QString url = r.url.toString();
  if (url.contains(QLatin1String{"8729210"})) {
    return mov::test::app::no_data();
  }
  if (url.contains(QLatin1String{"8771341"})) {
    return mov::test::app::refusal();
  }
  return gauge_beside_run(r, url.contains(QLatin1String{"8729840"}));
}

}  // namespace

// Saves, as above, "Compare all stations" of a run with 13 gauges:
// - all-stations-start-{light,dark}.png: before anything is downloaded;
// - all-stations-running-{light,dark}.png: with half of the answers;
// - all-stations-{light,dark}.png: compared, with the reasons of those that
//   have no numbers;
// - all-stations-small{,-dark}.png: that in the smallest window;
// - all-stations-shift.png: the shift opened from a row.
TEST_CASE("Screenshots of all stations compared", "[screenshot][run_window]") {
  using Theme = mov::app::Appearance::Theme;
  auto asked = std::make_shared<int>(0);
  auto holds = std::make_shared<bool>(true);
  PictureRig rig{[asked, holds](const mov::test::providers::HttpRequest& r) {
                   auto response = gauges_of_the_gulf(r);
                   *asked += 1;
                   if (*holds and *asked > 7) {
                     response.when = mov::test::providers::Hang{};
                   }
                   return response;
                 },
                 mov::test::ui::gauge_time};
  mov::app::AppState& state = rig.state();
  QQuickWindow& window = rig.window();
  window.resize(1280, 800);
  const auto& catalog = *state.stationLayers()->layer<Coops>()->catalog;
  std::vector<mov::test::app::RunStationAt> places;
  // Each run's storm half an hour later than the one before.
  double later = -1.5;
  for (const char* const id : compared_gauges) {
    INFO(id);
    const auto* const gauge =
        catalog.find(mov::core::StationId<Coops>::make(id).value());
    REQUIRE(gauge != nullptr);
    places.push_back({.name = id,
                      .lat = gauge->station.location.lat(),
                      .lon = gauge->station.location.lon(),
                      .later = later});
    later += 0.5;
  }
  const mov::view::LayerId run =
      add_model_run(state, mov::test::app::run_at(places), "Coarse mesh");
  QObject& dialog = *named(window, "allStationsDialog");
  mov::app::AllStations& all = *state.allStations();
  REQUIRE(QMetaObject::invokeMethod(
      &dialog, "compareAll",
      Q_ARG(mov::app::LayerKey, mov::app::LayerKey{run})));
  REQUIRE(mov::test::wait_until_opened(dialog));
  REQUIRE(mov::test::drive_until([&all] { return all.canStart(); }, 10s));
  shoot_both(rig, "all-stations-start");

  *asked = 0;
  all.start();
  REQUIRE(mov::test::drive_until([&all] { return all.progress() > 0.4; }, 20s));
  shoot_both(rig, "all-stations-running");
  all.cancel();
  *holds = false;
  all.start();
  REQUIRE(mov::test::drive_until([&all] { return not all.running(); }, 30s));
  // Pensacola's row, which has more to say.
  REQUIRE(named(window, "stationsList")->setProperty("currentIndex", 3));
  shoot_both(rig, "all-stations");

  window.resize(960, 600);
  rig.shoot("all-stations-small.png");
  rig.set_theme(Theme::Dark);
  rig.shoot("all-stations-small-dark.png");
  rig.set_theme(Theme::Light);
  window.resize(1280, 800);
  Q_EMIT all.shiftRequested(mov::app::LayerKey{run});
  const QObject& shift = *named(window, "shiftDialog");
  REQUIRE(mov::test::wait_until_opened(shift));
  rig.shoot("all-stations-shift.png");
}

// Saves, as above, Compare with a gauge and two runs of it:
// - compare-run-observed, compare-run-model, compare-run-minus: each measure,
//   the peaks against the highlighted run's, which the gauge missed; each also
//   at 960 × 600 with "-small";
// - compare-run-menu-{light,dark}.png: the measures to choose from;
// - comparison-same-times-{light,dark}.png: Details, both runs over the times
//   that they share.
TEST_CASE("Screenshots of the runs in Compare",
          "[screenshot][run_window][compare_runs]") {
  PictureRig rig{gauge_that(std::make_shared<GaugeDoes>(GaugeDoes::stops)),
                 mov::test::ui::gauge_time};
  mov::app::AppState& state = rig.state();
  rig.window().resize(1280, 1000);
  const mov::view::LayerId fine =
      add_model_run(state, mov::test::app::run_of_five_days(), "Fine mesh");
  const mov::view::LayerId coarse = add_model_run(
      state, mov::test::app::run_of_five_days(2.0, -0.3), "Coarse mesh");
  rig.select(coops("8729840"));
  fetch_days_of_run(rig);
  REQUIRE(wait_for_lines(state, 5));
  state.comparisonCard()->setSameTimes(true);
  REQUIRE(wait_for_lines(state, 5));
  shoot_both(rig, "comparison-same-times");

  const auto both_sizes = [&rig](const std::string& name) {
    rig.window().resize(1280, 800);
    shoot_both(rig, name);
    rig.window().resize(960, 600);
    shoot_both(rig, name + "-small");
    rig.window().resize(1280, 800);
  };
  mov::app::CompareSet& set = state.compare().set();
  mov::app::ComparePanel& panel = *state.comparePanel();
  set.add(coops("8729840"));
  set.add(mov::view::ProjectStationRef{.layer = fine, .station = 0});
  set.add(mov::view::ProjectStationRef{.layer = coarse, .station = 0});
  panel.setComparing(true);
  const auto lines = [&](std::size_t count, int measure) {
    return mov::test::drive_until(
        [&] {
          return panel.measureIndex() == measure and
                 panel.chart()->content().series().size() == count;
        },
        30s);
  };
  REQUIRE(lines(3, 0));
  panel.toggleHighlight(1);
  both_sizes("compare-run-observed");
  panel.setMeasureIndex(3);
  REQUIRE(lines(2, 3));
  both_sizes("compare-run-model");
  panel.setMeasureIndex(4);
  REQUIRE(lines(1, 4));
  both_sizes("compare-run-minus");

  auto* const menu =
      named(rig.window(), "measureMenu")->findChild<QObject*>("menuFieldPopup");
  REQUIRE(menu != nullptr);
  REQUIRE(QMetaObject::invokeMethod(menu, "open"));
  REQUIRE(mov::test::wait_until_opened(*menu));
  shoot_both(rig, "compare-run-menu");
}

// Saves compare-pressure{,-small}-{light,dark}.png: a storm's air pressure in
// two runs, each row with its lowest value.
TEST_CASE("Screenshots of a pressure in Compare",
          "[screenshot][run_window][compare_runs]") {
  PictureRig rig{gauge_that(std::make_shared<GaugeDoes>(GaugeDoes::stops)),
                 mov::test::ui::gauge_time};
  mov::app::AppState& state = rig.state();
  rig.window().resize(1280, 800);
  const auto add = [&state](double later, double deeper, const char* name) {
    state.compare().set().add(mov::view::ProjectStationRef{
        .layer = add_model_run(
            state, mov::test::app::run_of_pressure(later, deeper), name),
        .station = 0});
  };
  add(0.0, 0.0, "Fine mesh");
  add(2.0, 5.0, "Coarse mesh");
  mov::app::ComparePanel& panel = *state.comparePanel();
  panel.setComparing(true);
  REQUIRE(mov::test::drive_until(
      [&] { return panel.chart()->content().series().size() == 2; }, 30s));
  panel.toggleHighlight(0);
  shoot_both(rig, "compare-pressure");
  rig.window().resize(960, 600);
  shoot_both(rig, "compare-pressure-small");
}

// Saves, as above, the expanded chart over the recorded gauge, with its
// residual (docs/chart-design.md §7.2):
// - expanded-{light,dark}.png: the whole range, the pointer on it;
// - expanded-zoomed-{light,dark}.png: zoomed with a handle of the overview;
// - expanded-focus.png: the keyboard on it, with its ring and crosshair;
// - expanded-table-{light,dark}.png: that window as a table;
//   expanded-table-small.png: in the smallest window;
// - expanded-panes-{light,dark}.png: a third pane, of a made-up temperature:
//   no station sends three axes in one fetch;
// - expanded-small{,-scrolled}.png: that in the smallest window, where the
// panes
//   scroll over the time axis, at their top and at their end;
//   expanded-small-two.png: the residual's pane alone beside the first;
// - expanded-future.png: a week that ends after now, zoomed.
TEST_CASE("Screenshots of the expanded chart", "[screenshot][chart_window]") {
  PictureRig rig{mov::test::ui::RecordedAnswers{}, mov::test::ui::gauge_time};
  mov::app::AppState& state = rig.state();
  QQuickWindow& window = rig.window();
  using Theme = mov::app::Appearance::Theme;
  state.query()->chooseRange(last_3_days);
  rig.select(coops("8729840"));
  state.details()->series()->setVisible(2, true);
  mov::app::Chart& chart = *state.details()->chart();

  auto* const button = qobject_cast<QQuickItem*>(named(window, "expandButton"));
  REQUIRE(button != nullptr);
  REQUIRE(QMetaObject::invokeMethod(button, "click"));
  REQUIRE(
      mov::test::drive_until([&] { return chart.expanded()->active(); }, 5s));
  const auto both = [&](const char* light, const char* dark) {
    rig.shoot(light);
    rig.set_theme(Theme::Dark);
    rig.shoot(dark);
    rig.set_theme(Theme::Light);
  };
  rig.point_at(*chart.expanded(), 0.72);
  both("expanded-light.png", "expanded-dark.png");
  chart.expanded()->clearHover();

  // A hand on the overview's left handle, then on its right one.
  mov::test::Pointer hand{window};
  const auto drag_handle = [&](const char* name, double by) {
    auto* const handle = qobject_cast<QQuickItem*>(named(window, name));
    REQUIRE(handle != nullptr);
    const QPointF from = handle->mapToScene(
        QPointF{handle->width() / 2.0, handle->height() / 2.0});
    hand.drag(from, QPointF{by, 0.0});
    // Not left where a smaller window's plots come to lie.
    hand.hover(QPointF{-1.0, -1.0});
    static_cast<void>(wait_for_settled_frames(window, 10s));
  };
  drag_handle("brushStart", 260.0);
  drag_handle("brushEnd", -300.0);
  rig.point_at(*chart.expanded(), 0.4);
  both("expanded-zoomed-light.png", "expanded-zoomed-dark.png");
  chart.expanded()->clearHover();
  auto* const view =
      qobject_cast<QQuickItem*>(named(window, "expandedChartView"));
  REQUIRE(view != nullptr);
  // The brush gave it the focus without the ring.
  view->setFocus(false);
  view->forceActiveFocus(Qt::TabFocusReason);
  chart.expanded()->stepCursor(1);
  rig.shoot("expanded-focus.png");
  REQUIRE(chart.expanded()->clearKeyedCursor());

  // The table of that window, the keyboard on a row.
  auto* const choice = qobject_cast<QObject*>(named(window, "chartOrTable"));
  REQUIRE(choice != nullptr);
  REQUIRE(QMetaObject::invokeMethod(choice, "activated", Q_ARG(int, 1)));
  auto* const table = qobject_cast<QQuickItem*>(named(window, "chartTable"));
  auto* const rows = qobject_cast<QQuickItem*>(named(window, "tableList"));
  REQUIRE(table != nullptr);
  REQUIRE(rows != nullptr);
  REQUIRE(mov::test::drive_until(
      [&] { return rows->property("count").toInt() > 0; }, 5s));
  table->forceActiveFocus(Qt::TabFocusReason);
  REQUIRE(rows->setProperty("currentIndex", 4));
  both("expanded-table-light.png", "expanded-table-dark.png");
  window.resize(960, 600);
  static_cast<void>(wait_for_settled_frames(window, 10s));
  rig.shoot("expanded-table-small.png");
  window.resize(1280, 800);
  static_cast<void>(wait_for_settled_frames(window, 10s));
  REQUIRE(QMetaObject::invokeMethod(choice, "activated", Q_ARG(int, 0)));

  namespace chart_data = mov::test::chart;
  const std::span<const mov::app::ChartSeries> gauge = chart.content().series();
  std::vector<mov::app::ChartSeries> series{gauge.begin(), gauge.end()};
  const chart_data::SeriesSpec air{
      .role = mov::view::SeriesRole::other,
      .quantity = mov::core::Quantity::air_temperature,
      .begin = mov::test::ui::gauge_time - 72h,
      .sample =
          [](std::size_t i) {
            constexpr double samples_a_day = 240.0;
            return mov::core::finite_or_missing(
                17.0 +
                (4.0 * std::sin(2.0 * std::numbers::pi *
                                static_cast<double>(i) / samples_a_day)));
          },
      .unit = mov::core::TemperatureUnit::celsius};
  series.push_back(chart_data::chart_series(air, series.front().owner));
  chart_data::show_next(chart, chart_data::content_of(std::move(series)));
  chart.setVisible(3, true);
  chart.resetZoom();
  rig.point_at(*chart.expanded(), 0.3);
  both("expanded-panes-light.png", "expanded-panes-dark.png");
  window.resize(960, 600);
  static_cast<void>(wait_for_settled_frames(window, 10s));
  rig.point_at(*chart.expanded(), 0.3);
  rig.shoot("expanded-small.png");
  // The panel's chart has one of that name too.
  auto* const panes = view->findChild<QObject*>("panesScroller");
  REQUIRE(panes != nullptr);
  REQUIRE(panes->setProperty("contentY",
                             panes->property("contentHeight").toDouble() -
                                 panes->property("height").toDouble()));
  rig.shoot("expanded-small-scrolled.png");
  chart.setVisible(3, false);
  rig.shoot("expanded-small-two.png");
  chart.expanded()->clearHover();
  window.resize(1280, 800);

  const qint64 now = mov::test::ui::gauge_time.time_since_epoch() /
                     std::chrono::milliseconds{1};
  constexpr qint64 day = 86'400'000;
  rig.fetch_range(now - 3 * day, now + 4 * day);
  REQUIRE(mov::test::drive_until([&] { return not chart.expanded()->active(); },
                                 5s));
  REQUIRE(QMetaObject::invokeMethod(button, "click"));
  chart.zoomAt(0.43, 0.4);
  rig.shoot("expanded-future.png");
}

// Saves, as above, over the recorded buoy and river:
// - chart-no-values.png: a product without a value in the range, and so
//   without stat tiles;
// - chart-waves.png: the buoy's wave heights with gaps;
// - chart-river.png: a USGS gage height.
TEST_CASE("Screenshots of the chart over a buoy and a river",
          "[screenshot][chart_window]") {
  PictureRig rig{mov::test::ui::RecordedAnswers{}, mov::test::ui::buoy_time};
  mov::app::AppState& state = rig.state();
  state.query()->chooseRange(last_3_days);
  const auto buoy =
      mov::core::StationId<mov::core::provider::Ndbc>::make("44025");
  REQUIRE(buoy.has_value());
  rig.select(mov::view::CatalogRef<mov::core::provider::Ndbc>{.id = *buoy});
  // The buoy's anemometer was out: the default product has no values.
  REQUIRE(state.details()->stats()->rowCount({}) == 0);
  rig.shoot("chart-no-values.png");
  // Another column of the file that is there: no fetch.
  const QString wind = state.details()->seriesTitle();
  state.query()->chooseProduct(
      static_cast<int>(mov::view::NdbcColumn::wave_height));
  REQUIRE(mov::test::drive_until(
      [&] {
        return state.details()->kind() == mov::app::Details::Kind::Ready and
               state.details()->seriesTitle() != wind;
      },
      30s));
  rig.shoot("chart-waves.png", cards_quiet);
  const auto river =
      mov::core::StationId<mov::core::provider::Usgs>::make("USGS-01646500");
  REQUIRE(river.has_value());
  rig.select(mov::view::CatalogRef<mov::core::provider::Usgs>{.id = *river});
  rig.shoot("chart-river.png");
}

// Saves settings-mapbox.png beside main-window.png: Settings › Map after a
// Mapbox pick with no token stored (docs/gui-design.md §5.1): the
// fallback's "Use OpenFreeMap", the token field and its hint, and the
// toast. The map shows the theme's OpenFreeMap basemap meanwhile.
TEST_CASE("Screenshot of Settings › Map with Mapbox picked and no token",
          "[screenshot]") {
  const mov::test::ScratchDir dir;
  auto options = mov::app::AppServicesOptions::in_directory(dir.path());
  options.transport = [] {
    return std::make_unique<mov::test::providers::FakeTransport>(
        [](const mov::test::providers::HttpRequest&) {
          return mov::test::providers::FakeResponse{
              .what = mov::fetch::TransportErrc::host_not_found};
        });
  };
  mov::ui::CompositionRoot root{std::move(options), mov::ui::NoMapboxCheck{}};
  const mov::test::QmlWarnings warnings{root.engine()};
  QQuickWindow& window = load_main_window(root);
  wait_for_map(window);
  mov::app::AppState& state = root.state();
  state.appearance()->setTheme(mov::app::Appearance::Theme::Light);
  state.firstRun()->dismiss();

  state.mapSettings()->choose(mov::view::Basemap::mapbox);
  const mov::app::MapboxSetting& mapbox = *state.mapbox();
  REQUIRE(mov::test::drive_until(
      [&mapbox] {
        return mapbox.state() == mov::app::MapboxSetting::State::Absent;
      },
      10s));
  CHECK(state.mapSettings()->fallback());
  CHECK(state.mapSettings()->shown() == mov::view::Basemap::positron);
  CHECK(state.notifications()->rowCount({}) == 1);

  auto* const dialog =
      window.findChild<QObject*>(QStringLiteral("settingsDialog"));
  REQUIRE(dialog != nullptr);
  REQUIRE(QMetaObject::invokeMethod(dialog, "openAt",
                                    Q_ARG(QString, QStringLiteral("map"))));
  auto* const fallback =
      window.findChild<QQuickItem*>(QStringLiteral("mapboxFallback"));
  REQUIRE(fallback != nullptr);
  REQUIRE(
      mov::test::drive_until([fallback] { return fallback->isVisible(); }, 5s));
  auto* const field =
      window.findChild<QQuickItem*>(QStringLiteral("mapboxTokenField"));
  REQUIRE(field != nullptr);
  // The page scrolled to its end, where the token field is: the page's
  // height settles as its rows lay out, so it scrolls until the field
  // shows whole inside it.
  auto* const page = window.findChild<QQuickItem*>(QStringLiteral("mapPage"));
  REQUIRE(page != nullptr);
  REQUIRE(mov::test::drive_until(
      [page, field] {
        page->setProperty("contentY", page->property("contentHeight").toReal() -
                                          page->height());
        const QRectF shown = field->mapRectToItem(
            page, QRectF{0, 0, field->width(), field->height()});
        return field->isVisible() and shown.top() >= 0 and
               shown.bottom() <= page->height();
      },
      5s));
  if (not wait_for_settled_frames(window, 10s)) {
    WARN("The window was still changing after 10 s");
  }
  WARN("Screenshot: "
       << save_screenshot(window, "settings-mapbox.png").toStdString());
}

// ---- The export, as Main.qml wires it ----

namespace {

// The main window over a gauge's recorded chart, for Main.qml's part in an
// export and in quitting (decision 129). What the dialogs do themselves is in
// test_export_dialog.cpp.
class ExportWindow {
 public:
  ExportWindow() {
    mov::test::require_maplibre_provider();
    const QString style =
        QUrl::fromLocalFile(QString::fromStdString(
                                mov::test::fixture("ui/background-style.json")
                                    .generic_string()))
            .toString();
    window_ = &load_main_window(
        root_, {{QStringLiteral("openFreeMapStyles"), every_basemap(style)}});
    state().stationLayers()->install<mov::core::provider::Coops>(
        mov::test::four_coops_layer());
    state().selection()->select(coops("8729840"));
    REQUIRE(mov::test::drive_until(
        [this] {
          return state().details()->kind() == mov::app::Details::Kind::Ready;
        },
        30s));
  }

  [[nodiscard]] QQuickWindow& window() const { return *window_; }
  [[nodiscard]] mov::app::AppState& state() { return root_.state(); }
  [[nodiscard]] QQmlEngine& engine() { return root_.engine(); }
  [[nodiscard]] QObject& object(const char* name) const {
    auto* const found = window_->findChild<QObject*>(QString::fromLatin1(name));
    INFO(name);
    REQUIRE(found != nullptr);
    return *found;
  }
  /// Presses the button `name`.
  void press(const char* name) const {
    REQUIRE(QMetaObject::invokeMethod(&object(name), "click"));
  }
  /// Starts an export to file(), which stays under way until let_go().
  void start_export() {
    using mov::app::Export;
    pool_.hold(1);
    const QUrl proposed = state().exporter()->propose(
        Export::Scope::Station, Export::Format::Csv, Export::Series::Shown,
        Export::Range::Whole);
    REQUIRE(proposed.isLocalFile());
    state().fileSaver()->saveTo(
        QUrl::fromLocalFile(QFileInfo{file()}.absoluteFilePath()));
    REQUIRE(state().fileSaver()->saving());
  }
  /// Saves the session to a file, whose path it gives.
  std::filesystem::path save_session() {
    const std::filesystem::path path = dir_.path() / "ivan.movs";
    REQUIRE(state().sessions().save_as(path) ==
            mov::app::Sessions::SaveStart::started);
    REQUIRE(mov::test::drive_until(
        [this] { return not state().sessions().saving(); }, 30s));
    return path;
  }
  void let_go() {
    pool_.release();
    REQUIRE(mov::test::drive_until(
        [this] { return not state().fileSaver()->busy(); }, 30s));
  }
  [[nodiscard]] std::filesystem::path file() const {
    return dir_.path() / "a.csv";
  }

 private:
  mov::test::ScratchDir dir_;
  mov::ui::CompositionRoot root_{
      mov::test::shell_options(dir_.path(), mov::test::providers::answer),
      mov::ui::NoMapboxCheck{}};
  mov::test::QmlWarnings warnings_{root_.engine()};
  QQuickWindow* window_ = nullptr;
  mov::test::GlobalPool pool_{1};
};

}  // namespace

TEST_CASE("Export opens the main window's save dialog", "[export]") {
  ExportWindow rig;
  const QObject& save_dialog = rig.object("exportFileDialog");
  const auto choosing = [&rig] { return rig.state().fileSaver()->pending(); };
  CHECK_FALSE(choosing());
  rig.press("downloadDataButton");
  REQUIRE(mov::test::drive_until(
      [&] { return rig.object("exportDialog").property("opened").toBool(); },
      5s));
  rig.press("exportButton");
  REQUIRE(mov::test::drive_until(
      [&] { return save_dialog.property("visible").toBool(); }, 5s));
  CHECK(choosing());
  REQUIRE(QMetaObject::invokeMethod(&rig.object("exportFileDialog"), "reject"));
  CHECK(mov::test::drive_until([&] { return not choosing(); }, 5s));
}

// The window's button and the quit event the platforms send, for Qt.quit() and,
// on macOS, the Dock too.
TEST_CASE("The main window does not close over an export being saved",
          "[export][quit]") {
  ExportWindow rig;
  rig.start_export();
  CHECK_FALSE(rig.window().close());
  CHECK(rig.window().isVisible());
  CHECK(rig.state().quitGuard()->asking());
  rig.state().quitGuard()->keepSaving();

  QEvent quit{QEvent::Quit};
  QCoreApplication::sendEvent(QCoreApplication::instance(), &quit);
  CHECK_FALSE(quit.isAccepted());
  CHECK(rig.window().isVisible());
  CHECK(rig.state().quitGuard()->asking());
}

TEST_CASE("Quit in the question quits the application", "[export][quit]") {
  ExportWindow rig;
  // Main.qml's Qt.quit(). QCoreApplication::quit() itself does nothing
  // outside exec().
  int quits = 0;
  QObject::connect(&rig.engine(), &QQmlEngine::quit, &rig.window(),
                   [&quits] { ++quits; });
  rig.start_export();
  CHECK_FALSE(rig.window().close());
  REQUIRE(mov::test::drive_until(
      [&] { return rig.object("quitDialog").property("opened").toBool(); },
      5s));
  rig.press("quitAnywayButton");
  CHECK(quits == 1);
  // The quit closes the window, which asks no more.
  CHECK(rig.window().close());
  CHECK_FALSE(rig.window().isVisible());
  rig.let_go();
  CHECK_FALSE(std::filesystem::exists(rig.file()));
  CHECK(quits == 1);
}

TEST_CASE("A minimized main window comes back to ask", "[export][quit]") {
  ExportWindow rig;
  rig.start_export();
  rig.window().showMinimized();
  REQUIRE(rig.window().visibility() == QWindow::Minimized);
  CHECK_FALSE(rig.window().close());
  CHECK(rig.window().visibility() != QWindow::Minimized);
  CHECK(rig.window().isVisible());
}

namespace {

// The dialog `name` of the main window, once it is `opened`.
void require_opened(const ExportWindow& rig, const char* name, bool opened) {
  INFO(name);
  REQUIRE(mov::test::drive_until(
      [&] { return rig.object(name).property("opened").toBool() == opened; },
      5s));
}

// As Qt tells of a file opened from the Finder.
void send_open(const std::filesystem::path& file) {
  QFileOpenEvent event{QUrl::fromLocalFile(QFileInfo{file}.absoluteFilePath())};
  QCoreApplication::sendEvent(QCoreApplication::instance(), &event);
}

}  // namespace

// In run_main_window's order: made before the window, delivered once it is
// loaded.
TEST_CASE("Files named at the start show in the main window's Add data",
          "[files_to_open]") {
  const mov::test::ScratchDir dir;
  const QDir folder{QFileInfo{dir.path()}.absoluteFilePath()};
  REQUIRE(folder.mkdir(QStringLiteral("run 1")));
  std::filesystem::copy_file(mov::test::fixture("io/imeds/tabs.imeds"),
                             dir.path() / "tabs.imeds");
  mov::ui::FilesToOpen files{
      *qGuiApp,
      {QStringLiteral("metoceanviewer"), QStringLiteral("tabs.imeds"),
       QStringLiteral("run 1")},
      folder};
  ExportWindow rig;
  mov::app::AddData& add_data = *rig.state().addData();
  files.deliver_to(add_data, rig.window());
  // The folder is refused, which the dialog shows.
  require_opened(rig, "addDataDialog", true);
  REQUIRE(mov::test::drive_until([&] { return add_data.pendingCount() == 0; },
                                 30s));
  CHECK(add_data.addedCount() == 1);
  CHECK(add_data.problemCount() == 1);
  CHECK(add_data.files()->rowCount({}) == 2);
}

TEST_CASE("A file opened from the system brings the main window up",
          "[files_to_open]") {
  ExportWindow rig;
  mov::ui::FilesToOpen files{*qGuiApp, {}, QDir{}};
  files.deliver_to(*rig.state().addData(), rig.window());
  rig.window().showMinimized();
  REQUIRE(rig.window().visibility() == QWindow::Minimized);
  send_open(mov::test::fixture("io/imeds/tabs.imeds"));
  CHECK(rig.window().visibility() != QWindow::Minimized);
  CHECK(rig.window().isVisible());
}

TEST_CASE("Add data covers the question that Quit asks and gives way to it",
          "[export][quit][files_to_open]") {
  ExportWindow rig;
  mov::ui::FilesToOpen files{*qGuiApp, {}, QDir{}};
  files.deliver_to(*rig.state().addData(), rig.window());
  rig.start_export();
  CHECK_FALSE(rig.window().close());
  require_opened(rig, "quitDialog", true);
  const auto has_focus = [&rig](const char* name) {
    return rig.object(name).property("activeFocus").toBool();
  };
  REQUIRE(mov::test::drive_until([&] { return has_focus("quitDialog"); }, 5s));

  // A folder: refused at once, while the pool holds the export.
  const mov::test::ScratchDir folder;
  send_open(folder.path());
  require_opened(rig, "addDataDialog", true);
  CHECK(has_focus("addDataDialog"));
  CHECK(rig.state().quitGuard()->asking());
  rig.press("doneButton");
  require_opened(rig, "addDataDialog", false);
  CHECK(rig.object("quitDialog").property("opened").toBool());
  CHECK(mov::test::drive_until([&] { return has_focus("quitDialog"); }, 5s));
  rig.press("keepSavingButton");
  CHECK_FALSE(rig.state().quitGuard()->asking());
}

// The window's title, and what closes it, with a session.
TEST_CASE("The main window's title names the session", "[session]") {
  ExportWindow rig;
  const QString app = QGuiApplication::applicationDisplayName();
  const auto title_is = [&](const QString& title) {
    INFO(rig.window().title().toStdString());
    return mov::test::drive_until([&] { return rig.window().title() == title; },
                                  5s);
  };
  CHECK(title_is(app));
  mov::test::app::add_table(*rig.state().projectLayers(),
                            mov::test::app::run_table(),
                            QStringLiteral("run.nc"));
  CHECK(title_is(QStringLiteral("Untitled* – ") + app));
  rig.save_session();
  CHECK(title_is(QStringLiteral("ivan.movs – ") + app));
  rig.state().projectLayers()->setLineStyle(0, 2);
  CHECK(title_is(QStringLiteral("ivan.movs* – ") + app));
}

TEST_CASE("The main window does not close over unsaved work",
          "[session][quit]") {
  ExportWindow rig;
  int quits = 0;
  QObject::connect(&rig.engine(), &QQmlEngine::quit, &rig.window(),
                   [&quits] { ++quits; });
  mov::test::app::add_table(*rig.state().projectLayers(),
                            mov::test::app::run_table(),
                            QStringLiteral("run.nc"));
  rig.save_session();
  rig.state().projectLayers()->setLineStyle(0, 2);

  // The window's button, and the quit event: Qt.quit()'s, and on macOS that of
  // the application menu and the Dock.
  CHECK_FALSE(rig.window().close());
  CHECK(rig.window().isVisible());
  require_opened(rig, "unsavedDialog", true);
  rig.press("cancelUnsavedButton");
  require_opened(rig, "unsavedDialog", false);
  QEvent quit{QEvent::Quit};
  QCoreApplication::sendEvent(QCoreApplication::instance(), &quit);
  CHECK_FALSE(quit.isAccepted());
  CHECK(rig.window().isVisible());
  require_opened(rig, "unsavedDialog", true);

  SECTION("Save, then it quits") {
    rig.press("saveFirstButton");
    CHECK(mov::test::drive_until([&] { return quits == 1; }, 30s));
    CHECK_FALSE(rig.state().sessions().changed());
  }
  SECTION("Don't save") {
    rig.press("discardButton");
    CHECK(quits == 1);
  }
  CHECK(rig.window().close());
  CHECK_FALSE(rig.window().isVisible());
  CHECK(quits == 1);
}

// On Windows nothing closes the window then, so it has to come by itself.
TEST_CASE("A minimized main window comes back to ask at a log out",
          "[session][quit]") {
  ExportWindow rig;
  mov::test::app::add_table(*rig.state().projectLayers(),
                            mov::test::app::run_table(),
                            QStringLiteral("run.nc"));
  rig.window().showMinimized();
  REQUIRE(rig.window().visibility() == QWindow::Minimized);
  CHECK_FALSE(rig.state().quitGuard()->request_log_out());
  CHECK(rig.window().visibility() != QWindow::Minimized);
  require_opened(rig, "unsavedDialog", true);
}

// One question for both: the session's, which says what becomes of the export.
TEST_CASE("A quit over unsaved work and an export asks once",
          "[session][export][quit]") {
  ExportWindow rig;
  mov::test::app::add_table(*rig.state().projectLayers(),
                            mov::test::app::run_table(),
                            QStringLiteral("run.nc"));
  rig.start_export();
  CHECK_FALSE(rig.window().close());
  require_opened(rig, "unsavedDialog", true);
  CHECK(rig.object("exportLost").property("visible").toBool());
  CHECK_FALSE(rig.state().quitGuard()->asking());
  rig.press("discardButton");
  CHECK(rig.window().close());
  rig.let_go();
  CHECK_FALSE(std::filesystem::exists(rig.file()));
}

TEST_CASE("The main window's session choosers", "[session]") {
  ExportWindow rig;
  const auto visible = [&rig](const char* name) {
    return mov::test::drive_until(
        [&] { return rig.object(name).property("visible").toBool(); }, 5s);
  };
  const auto run = [&rig](const char* command) {
    auto* const actions =
        rig.object("shell").property("actions").value<QObject*>();
    REQUIRE(actions != nullptr);
    REQUIRE(QMetaObject::invokeMethod(
        actions->property(command).value<QObject*>(), "trigger"));
  };
  run("openSession");
  CHECK(visible("sessionChooser"));
  REQUIRE(QMetaObject::invokeMethod(&rig.object("sessionChooser"), "reject"));
  mov::test::app::add_table(*rig.state().projectLayers(),
                            mov::test::app::run_table(),
                            QStringLiteral("run.nc"));
  run("newSession");
  require_opened(rig, "unsavedDialog", true);
  rig.press("saveFirstButton");
  CHECK(visible("sessionFileDialog"));
  // Dismissed, New is given up.
  REQUIRE(
      QMetaObject::invokeMethod(&rig.object("sessionFileDialog"), "reject"));
  REQUIRE(mov::test::drive_until(
      [&] {
        return not rig.object("sessionFileDialog").property("visible").toBool();
      },
      5s));
  rig.save_session();
  CHECK(rig.state().projectLayers()->count() == 1);
}

TEST_CASE("A session opened from the system asks over unsaved work",
          "[session][files_to_open]") {
  ExportWindow rig;
  mov::ui::FilesToOpen files{*qGuiApp, {}, QDir{}};
  files.deliver_to(*rig.state().addData(), rig.window());
  mov::test::app::add_table(*rig.state().projectLayers(),
                            mov::test::app::run_table(),
                            QStringLiteral("run.nc"));
  const auto path = rig.save_session();
  rig.state().projectLayers()->setLineStyle(0, 2);
  send_open(path);
  require_opened(rig, "unsavedDialog", true);
  CHECK(mov::test::drive_until(
      [&] {
        return rig.object("unsavedDialog").property("activeFocus").toBool();
      },
      5s));
  rig.press("discardButton");
  CHECK(mov::test::drive_until(
      [&] { return not rig.state().sessions().changed(); }, 30s));
}

// Saves the session's menu, its recent files and its questions for review, each
// light and dark, at 1280 x 800 and in the smallest window (-small):
// session-{menu,recent,unsaved,files,quit,replace}-*.png. On the default
// basemap (network), so hidden; run it by name:
//   build/<preset>/tests/ui/mov_ui_tests "[session-screenshot]"
TEST_CASE("Screenshots of the session's menu and questions",
          "[.][screenshot][session-screenshot]") {
  PictureRig rig{mov::test::providers::answer};
  mov::app::AppState& state = rig.state();
  QQuickWindow& window = rig.window();
  const mov::test::ScratchDir dir;
  const auto add = [&state] {
    mov::test::app::add_table(*state.projectLayers(),
                              mov::test::app::run_table(),
                              QStringLiteral("run.nc"));
  };
  const auto settle = [&state] {
    REQUIRE(mov::test::drive_until(
        [&state] {
          return not state.sessions().saving() and
                 not state.sessions().opening();
        },
        30s));
  };
  const auto save = [&](const char* name) {
    REQUIRE(state.sessions().save_as(dir / name) ==
            mov::app::Sessions::SaveStart::started);
    settle();
  };
  const auto object = [&window](const char* name) {
    auto* const found = window.findChild<QObject*>(QString::fromLatin1(name));
    INFO(name);
    REQUIRE(found != nullptr);
    return found;
  };
  using Theme = mov::app::Appearance::Theme;
  // `name` is shown by `open` and taken away by `close`.
  const auto shoot_all = [&](const std::string& name, const auto& open,
                             const auto& close) {
    for (const auto& [theme, word] :
         {std::pair{Theme::Light, "light"}, std::pair{Theme::Dark, "dark"}}) {
      rig.set_theme(theme);
      for (const auto& [size, suffix] :
           {std::pair{QSize{1280, 800}, "-"}, {QSize{960, 600}, "-small-"}}) {
        window.resize(size);
        open();
        rig.shoot((name + suffix + word + ".png").c_str(), cards_quiet);
        close();
      }
    }
    window.resize(1280, 800);
  };
  add();
  save("Hurricane Ivan, run 3.movs");
  add();
  save("a folder's first look at the tides of Pensacola and Mobile.movs");
  save("ivan.movs");
  QObject* const menu = object("brandMenu");
  const auto toggle = [&](bool open) {
    REQUIRE(QMetaObject::invokeMethod(menu, open ? "open" : "close"));
  };
  shoot_all("session-menu", [&] { toggle(true); }, [&] { toggle(false); });
  shoot_all(
      "session-recent",
      [&] {
        toggle(true);
        REQUIRE(QMetaObject::invokeMethod(object("recentMenu"), "open"));
      },
      [&] { toggle(false); });
  state.projectLayers()->setLineStyle(0, 2);
  mov::app::SessionCommands& commands = *state.sessionCommands();
  const auto open_recent = [&] {
    commands.openRecent(state.recentSessions()->rows()[1]);
  };
  const auto give_up = [&commands] {
    commands.giveUp(commands.question().kind);
  };
  shoot_all("session-unsaved", [&] { open_recent(); }, give_up);
  shoot_all("session-quit", [&] { CHECK_FALSE(window.close()); }, give_up);
  save("ivan.movs");
  state.addData()->addFiles({QUrl::fromLocalFile(QString::fromStdString(
      mov::test::fixture("io/hwm/hwm_header.csv").generic_string()))});
  REQUIRE(mov::test::drive_until(
      [&] { return state.sessions().at_stake().has_value(); }, 30s));
  shoot_all("session-files", [&] { open_recent(); }, give_up);
  state.addData()->cancel_all(QStringLiteral("Not added."));
  std::ofstream{dir / "ivan.movs"} << "not ours";
  state.projectLayers()->setLineStyle(0, 1);
  shoot_all(
      "session-replace",
      [&] {
        commands.save();
        settle();
      },
      give_up);
}

// Saves, as above, what moves in a chart (docs/chart-design.md §7.1), each 0,
// 50, 100, 200 and 300 ms after it began, and the lines 500 and 800 ms too:
// - motion-lines-{000,050,100,200,300,500,800}.png: a station's lines draw in,
//   at first as the card slides in and grows from its size while it loaded;
// - motion-residual-*.png: the residual's pane comes;
// - motion-residual-off-*.png: and goes.
TEST_CASE("Screenshots of a chart's motion", "[screenshot][chart_motion]") {
  mov::test::ManualAnimation clock;  // before the window, whose clock it is
  PictureRig rig{mov::test::ui::RecordedAnswers{}, mov::test::ui::gauge_time};
  mov::app::AppState& state = rig.state();
  QQuickWindow& window = rig.window();
  window.resize(1280, 1000);
  state.query()->chooseRange(last_3_days);
  // The light basemap has come, and nothing else is to.
  rig.shoot("motion-before.png");
  const auto shoot_steps = [&](const std::string& name) {
    for (const auto& [at, step] :
         {std::pair{"000", 0ms}, std::pair{"050", 50ms}, std::pair{"100", 50ms},
          std::pair{"200", 100ms}, std::pair{"300", 100ms}}) {
      clock.pass(step);
      rig.shoot((name + "-" + at + ".png").c_str(), cards_quiet);
    }
  };

  REQUIRE(window.setProperty("motion", true));
  rig.select(coops("8729840"));
  mov::app::Chart& chart = *state.details()->chart();
  // The view has begun to draw them in.
  REQUIRE(mov::test::drive_until([&] { return chart.unseenDebuts().isEmpty(); },
                                 5s));
  shoot_steps("motion-lines");
  clock.pass(200ms);
  rig.shoot("motion-lines-500.png", cards_quiet);
  clock.pass(300ms);
  rig.shoot("motion-lines-800.png", cards_quiet);

  const auto toggle = [&window](bool shown) {
    QQuickItem* const chip =
        mov::test::item_in(*window.contentItem(), "seriesChip2");
    REQUIRE(chip->property("checked").toBool() != shown);
    REQUIRE(QMetaObject::invokeMethod(chip, "click"));
  };
  const auto panes = [&](int count) {
    REQUIRE(mov::test::drive_until(
        [&] { return chart.panel()->panes()->rowCount({}) == count; }, 5s));
  };
  const QQuickItem& card =
      *mov::test::item_in(*window.contentItem(), "detailsFrame");
  const double low = card.height();
  toggle(true);
  panes(2);
  shoot_steps("motion-residual");
  CHECK(card.height() == low + 130.0);
  toggle(false);
  panes(1);
  shoot_steps("motion-residual-off");
  CHECK(card.height() == low);
  // Nothing is left of it.
  CHECK_FALSE(
      mov::test::item_in(*window.contentItem(), "plotsSnapshot")->isVisible());
}

// ---- Compare mode ----

namespace {

// The recorded gauge under other names, each at a level and a range of its own,
// which leaves the real one's shape: 8735180 stands `raised`, and so on.
// 8761305 is refused, 8747437 never answered, and 8741533 has no observations.
class ComparedAnswers {
 public:
  [[nodiscard]] mov::test::providers::FakeResponse operator()(
      const mov::test::providers::HttpRequest& r) const {
    using mov::test::providers::FakeAnswer;
    auto response = recorded_(r);
    if (not mov::test::providers::is_coops(r)) {
      return response;
    }
    const QString station =
        QUrlQuery{r.url}.queryItemValue(QStringLiteral("station"));
    if (station == QStringLiteral("8761305")) {
      return mov::test::providers::json("no", 403);
    }
    if (station == QStringLiteral("8747437")) {
      return mov::test::providers::hang(r);
    }
    if (station == QStringLiteral("8741533") and
        not r.url.toString().contains(QStringLiteral("product=predictions"))) {
      return mov::test::providers::json(
          mov::test::providers::bytes_of("io/coops/error_no_data.json"));
    }
    // A span's iterator is a class everywhere, an array's a pointer in some
    // libraries only.
    const std::span known{gauges};
    const auto made = std::ranges::find(known, station, &Gauge::id);
    auto* const answer = std::get_if<FakeAnswer>(&response.what);
    if (made == known.end() or answer == nullptr) {
      return response;
    }
    QJsonObject body = QJsonDocument::fromJson(answer->body).object();
    for (const char* const name : {"data", "predictions"}) {
      const QLatin1String key{name};
      QJsonArray rows = body.value(key).toArray();
      for (auto&& row : rows) {
        QJsonObject fields = row.toObject();
        const double value = fields.value(u"v").toString().toDouble();
        fields[QStringLiteral("v")] =
            QString::number((value * made->scale) + made->raised, 'f', 3);
        row = fields;
      }
      if (not rows.isEmpty()) {
        body[key] = rows;
      }
    }
    answer->body = QJsonDocument{body}.toJson(QJsonDocument::Compact);
    return response;
  }

 private:
  struct Gauge {
    QString id;
    double scale;
    double raised;
  };
  static inline const std::array gauges{
      Gauge{.id = QStringLiteral("8735180"), .scale = 0.8, .raised = 0.25},
      Gauge{.id = QStringLiteral("8729108"), .scale = 1.3, .raised = -0.1},
      Gauge{.id = QStringLiteral("8737048"), .scale = 1.6, .raised = 0.1},
      Gauge{.id = QStringLiteral("8729210"), .scale = 1.1, .raised = -0.3},
      Gauge{.id = QStringLiteral("8732828"), .scale = 0.6, .raised = 0.05},
  };
  mov::test::ui::RecordedAnswers recorded_;
};

}  // namespace

// Saves, as above, the card in Compare mode (docs/chart-design.md §7.3), over
// the recorded gauge and others made from it; each also at 960 × 600 with
// "-small":
// - compare-one-{light,dark}.png: one station;
// - compare-three-{light,dark}.png: three, and the selected one that is none of
//   them, in its row; compare-highlight-{light,dark}.png: B stands out;
// - compare-six-{light,dark}.png: six, in two columns;
//   compare-six-residual.png: their residuals;
// - compare-mixed-{light,dark}.png: one refused, one that loads for ever;
//   compare-five-mixed: a fifth, so in two columns;
// - compare-empty.png: none yet; compare-full.png: no room for the selected
//   one;
// - compare-two-{light,dark}.png and compare-five-{light,dark}.png: two and
//   five, with "Remove all" hovered in compare-five-hover.png;
// - compare-cleared-{light,dark}.png: after it, without a selected station and,
//   in compare-cleared-selected.png, with one, Undo having the focus.
TEST_CASE("Screenshots of the compared stations",
          "[screenshot][compare_window][compare]") {
  PictureRig rig{ComparedAnswers{}, mov::test::ui::gauge_time};
  mov::app::AppState& state = rig.state();
  using Theme = mov::app::Appearance::Theme;
  state.query()->chooseRange(last_3_days);
  rig.select(coops("8729840"));

  mov::app::CompareSet& set = state.compare().set();
  mov::app::ComparePanel& panel = *state.comparePanel();
  const auto add = [&](std::initializer_list<const char*> stations,
                       std::size_t loaded) {
    for (const char* const station : stations) {
      set.add(coops(station));
    }
    REQUIRE(mov::test::drive_until(
        [&] {
          return state.comparePanel()->chart()->content().series().size() ==
                 loaded;
        },
        30s));
  };
  const auto clear = [&] {
    while (panel.count() > 0) {
      panel.remove(0);
    }
  };
  const auto shoot_all = [&](const std::string& name) {
    const auto shot = [&](const std::string& file) {
      rig.shoot((file + ".png").c_str(), cards_quiet);
    };
    rig.window().resize(1280, 800);
    shot(name + "-light");
    rig.window().resize(960, 600);
    shot(name + "-small-light");
    rig.set_theme(Theme::Dark);
    shot(name + "-small-dark");
    rig.window().resize(1280, 800);
    shot(name + "-dark");
    rig.set_theme(Theme::Light);
  };

  panel.setComparing(true);
  rig.shoot("compare-empty.png", cards_quiet);
  add({"8729840"}, 1);
  shoot_all("compare-one");
  add({"8735180", "8729108"}, 3);
  state.selection()->select(coops("8737048"));
  shoot_all("compare-three");
  panel.toggleHighlight(1);
  shoot_all("compare-highlight");
  panel.toggleHighlight(1);
  add({"8737048", "8729210", "8732828"}, 6);
  shoot_all("compare-six");
  state.selection()->select(coops("8761305"));
  rig.shoot("compare-full.png", cards_quiet);
  panel.setMeasureIndex(2);
  rig.shoot("compare-six-residual.png", cards_quiet);
  panel.setMeasureIndex(0);
  clear();
  // The silent one last: a network's next station waits for it.
  add({"8729840", "8735180", "8761305", "8747437"}, 2);
  REQUIRE(mov::test::drive_until(
      [&] {
        return panel.data(panel.index(2), mov::app::ComparePanel::ActionRole)
                   .value<mov::app::ComparePanel::RowAction>() ==
               mov::app::ComparePanel::RowAction::Retry;
      },
      30s));
  shoot_all("compare-mixed");
  // As chips: a Retry, and two that wait, with Cancel.
  add({"8729108"}, 2);
  shoot_all("compare-five-mixed");

  clear();
  add({"8729840", "8735180"}, 2);
  shoot_all("compare-two");
  add({"8729108", "8737048", "8729210"}, 5);
  shoot_all("compare-five");
  auto* const remove_all =
      rig.window().findChild<QQuickItem*>(QStringLiteral("compareClearButton"));
  REQUIRE(remove_all != nullptr);
  mov::test::Pointer pointer{rig.window()};
  pointer.hover(remove_all->mapToScene(
      QPointF{remove_all->width() / 2, remove_all->height() / 2}));
  rig.shoot("compare-five-hover.png", cards_quiet);
  pointer.hover(QPointF{4, 4});
  remove_all->forceActiveFocus(Qt::TabFocusReason);
  REQUIRE(QMetaObject::invokeMethod(remove_all, "click"));
  rig.shoot("compare-cleared-selected.png", cards_quiet);
  state.selection()->clear();
  shoot_all("compare-cleared");
}

// Saves, as above, a Refresh in Details and in Compare mode, each also at
// 960 × 600 with "-small", {light,dark}:
// - refresh-details, refresh-compare: under way, over the data from before;
// - refresh-details-vain, refresh-compare-vain: it brought nothing.
TEST_CASE("Screenshots of a refresh", "[screenshot][compare]") {
  enum class Then : std::uint8_t { answers, hangs, refuses };
  auto then = std::make_shared<Then>(Then::answers);
  PictureRig rig{[then, recorded = ComparedAnswers{}](
                     const mov::test::providers::HttpRequest& r) {
                   switch (*then) {
                     case Then::hangs:
                       return mov::test::providers::hang(r);
                     case Then::refuses:
                       return mov::test::providers::json("no", 403);
                     case Then::answers:
                       break;
                   }
                   return recorded(r);
                 },
                 mov::test::ui::gauge_time};
  mov::app::AppState& state = rig.state();
  using Theme = mov::app::Appearance::Theme;
  const auto shoot_all = [&](const std::string& name) {
    const auto shot = [&](const std::string& file) {
      rig.shoot((file + ".png").c_str(), cards_quiet);
    };
    rig.window().resize(1280, 800);
    shot(name + "-light");
    rig.window().resize(960, 600);
    shot(name + "-small-light");
    rig.set_theme(Theme::Dark);
    shot(name + "-small-dark");
    rig.window().resize(1280, 800);
    shot(name + "-dark");
    rig.set_theme(Theme::Light);
  };
  const auto until = [](const auto& done) {
    REQUIRE(mov::test::drive_until(done, 30s));
  };
  state.query()->chooseRange(last_3_days);
  rig.select(coops("8729840"));
  mov::app::Details& details = *state.details();

  *then = Then::hangs;
  details.refresh();
  until([&] { return details.progressKnown(); });
  shoot_all("refresh-details");
  details.cancel();
  *then = Then::refuses;
  details.refresh();
  until([&] { return not details.notRefreshed().isEmpty(); });
  shoot_all("refresh-details-vain");

  *then = Then::answers;
  mov::app::ComparePanel& panel = *state.comparePanel();
  for (const char* const station : {"8729840", "8735180", "8729108"}) {
    state.compare().set().add(coops(station));
  }
  panel.setComparing(true);
  until([&] { return panel.allLoaded() and panel.hasChart(); });
  *then = Then::hangs;
  panel.refresh();
  until([&] {
    return panel.data(panel.index(0), mov::app::ComparePanel::DetailRole)
        .toString()
        .contains(u"requests");
  });
  shoot_all("refresh-compare");
  for (int row = 0; row < panel.count(); ++row) {
    panel.cancel(row);
  }
  *then = Then::refuses;
  panel.refresh();
  until([&] { return panel.loadedText().endsWith(u" not refreshed"); });
  shoot_all("refresh-compare-vain");
}

// Saves, as above, the comparison over the window (docs/chart-design.md §7.2,
// §7.3), of the recorded gauge and two made from it:
// - expanded-compare-{light,dark}.png: overlaid;
// - expanded-stacked-{light,dark}.png: each in its pane;
//   expanded-stacked-small.png: in the smallest window;
// - expanded-compare-table-{light,dark}.png: as a table;
// - export-compare.png: the export dialog over it;
// - export-compare-notes.png, -small.png: the same with a station that is
//   refused, and one with predictions alone;
//   export-compare-notes-file.png: the PNG that it exports.
TEST_CASE("Screenshots of the comparison over the window",
          "[screenshot][compare_window][compare]") {
  PictureRig rig{ComparedAnswers{}, mov::test::ui::gauge_time};
  mov::app::AppState& state = rig.state();
  QQuickWindow& window = rig.window();
  using Theme = mov::app::Appearance::Theme;
  state.query()->chooseRange(last_3_days);
  rig.select(coops("8729840"));
  const std::array members{"8729840", "8735180", "8729108"};
  std::ranges::for_each(
      members, [&](const char* id) { state.compare().set().add(coops(id)); });
  state.comparePanel()->setComparing(true);
  const mov::app::Chart& chart = *state.comparePanel()->chart();
  REQUIRE(mov::test::drive_until(
      [&] { return chart.content().series().size() == members.size(); }, 30s));
  const auto click = [&window](const char* name) {
    auto* const button = qobject_cast<QQuickItem*>(named(window, name));
    REQUIRE(button != nullptr);
    REQUIRE(QMetaObject::invokeMethod(button, "click"));
  };
  const auto choose = [&window](const char* name, int index) {
    auto* const control = named(window, name);
    REQUIRE(control != nullptr);
    REQUIRE(QMetaObject::invokeMethod(control, "activated", Q_ARG(int, index)));
  };
  const auto both = [&](const std::string& name) {
    rig.shoot((name + "-light.png").c_str());
    rig.set_theme(Theme::Dark);
    rig.shoot((name + "-dark.png").c_str());
    rig.set_theme(Theme::Light);
  };
  click("expandButton");
  REQUIRE(
      mov::test::drive_until([&] { return chart.expanded()->active(); }, 5s));
  rig.point_at(*chart.expanded(), 0.6);
  both("expanded-compare");
  chart.expanded()->clearHover();
  choose("layoutControl", 1);
  both("expanded-stacked");
  window.resize(960, 600);
  static_cast<void>(wait_for_settled_frames(window, 10s));
  rig.shoot("expanded-stacked-small.png");
  window.resize(1280, 800);
  choose("chartOrTable", 1);
  auto* const rows = named(window, "tableList");
  REQUIRE(rows != nullptr);
  REQUIRE(mov::test::drive_until(
      [&] { return rows->property("count").toInt() > 0; }, 5s));
  both("expanded-compare-table");
  click("expandedExportButton");
  rig.shoot("export-compare.png");

  state.compare().set().add(coops("8761305"));
  state.compare().set().add(coops("8741533"));
  REQUIRE(mov::test::drive_until(
      [&] { return chart.content().series().size() == members.size() + 1; },
      30s));
  rig.shoot("export-compare-notes.png");
  window.resize(960, 600);
  rig.shoot("export-compare-notes-small.png");
  using mov::app::Export;
  Export& exporter = *state.exporter();
  REQUIRE_FALSE(exporter
                    .propose(Export::Scope::Compare, Export::Format::Png,
                             Export::Series::Shown, Export::Range::Window)
                    .isEmpty());
  state.fileSaver()->saveTo(QUrl::fromLocalFile(
      QDir(QStringLiteral(MOV_SCREENSHOT_DIR))
          .filePath(QStringLiteral("export-compare-notes-file.png"))));
  REQUIRE(mov::test::drive_until([&] { return not state.fileSaver()->busy(); },
                                 30s));
}

// For review: three runs whose lines are solid, in long dashes and dotted
// (docs/chart-design.md §5.2), as line-styles-<where>-<light|dark>.png:
// - details-<style>: a run in the Details card; details-<style>.pdf and
//   -export.png: its exports, in print's light colors;
// - compare, expanded: the three together, in the card and over the window;
//   both again as high-contrast-<where>.
// Hidden: 20 pictures; run it by name.
TEST_CASE("Screenshots of the line styles",
          "[.][screenshot][line-style-screenshot]") {
  PictureRig rig{ComparedAnswers{}, mov::test::ui::gauge_time};
  mov::app::AppState& state = rig.state();
  mov::app::ProjectLayerListModel& projects = *state.projectLayers();
  using Theme = mov::app::Appearance::Theme;
  struct Run {
    const char* name;
    double later;
    double higher;
    const char* style;
  };
  constexpr std::array runs{
      Run{.name = "Fine mesh", .later = 0.0, .higher = 0.0, .style = "solid"},
      Run{.name = "Coarse mesh",
          .later = 2.0,
          .higher = -0.25,
          .style = "long-dashes"},
      Run{.name = "No waves",
          .later = -1.5,
          .higher = -0.55,
          .style = "dotted"}};
  std::vector<mov::view::StationRef> stations;
  for (int row = 0; const Run& run : runs) {
    const mov::view::LayerId layer = mov::test::app::add_table(
        projects, mov::test::app::run_of_five_days(run.later, run.higher),
        QString::fromLatin1(run.name));
    projects.setModel(row, true);
    projects.setLineStyle(row, row);
    stations.emplace_back(
        mov::view::ProjectStationRef{.layer = layer, .station = 0});
    ++row;
  }
  const auto both = [&rig](const std::string& name) {
    rig.shoot(("line-styles-" + name + "-light.png").c_str(), cards_quiet);
    rig.set_theme(Theme::Dark);
    rig.shoot(("line-styles-" + name + "-dark.png").c_str(), cards_quiet);
    rig.set_theme(Theme::Light);
  };
  const auto exported = [&state](mov::app::Export::Scope scope,
                                 const std::string& name) {
    using mov::app::Export;
    Export& exporter = *state.exporter();
    for (const auto& [format, ending] :
         {std::pair{Export::Format::Png, "-export.png"},
          std::pair{Export::Format::Pdf, ".pdf"}}) {
      REQUIRE_FALSE(exporter
                        .propose(scope, format, Export::Series::Shown,
                                 Export::Range::Window)
                        .isEmpty());
      state.fileSaver()->saveTo(
          QUrl::fromLocalFile(QDir(QStringLiteral(MOV_SCREENSHOT_DIR))
                                  .filePath(QString::fromStdString(
                                      "line-styles-" + name + ending))));
      REQUIRE(mov::test::drive_until(
          [&] { return not state.fileSaver()->busy(); }, 30s));
    }
  };
  for (std::size_t i = 0; i < runs.size(); ++i) {
    rig.select(stations.at(i));
    const std::string name = std::string{"details-"} + runs.at(i).style;
    both(name);
    exported(mov::app::Export::Scope::Station, name);
  }
  std::ranges::for_each(stations, [&state](const mov::view::StationRef& run) {
    state.compare().set().add(run);
  });
  state.comparePanel()->setComparing(true);
  const mov::app::Chart& chart = *state.comparePanel()->chart();
  REQUIRE(mov::test::drive_until(
      [&] { return chart.content().series().size() == runs.size(); }, 30s));
  both("compare");
  exported(mov::app::Export::Scope::Compare, "compare");
  REQUIRE(rig.tokens().setProperty("highContrast", true));
  both("high-contrast-compare");
  REQUIRE(rig.tokens().setProperty("highContrast", false));
  auto* const expand =
      qobject_cast<QQuickItem*>(named(rig.window(), "expandButton"));
  REQUIRE(expand != nullptr);
  REQUIRE(QMetaObject::invokeMethod(expand, "click"));
  REQUIRE(
      mov::test::drive_until([&] { return chart.expanded()->active(); }, 5s));
  rig.point_at(*chart.expanded(), 0.6);
  both("expanded");
  REQUIRE(rig.tokens().setProperty("highContrast", true));
  both("high-contrast-expanded");
}
