// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// GUI tests (label gui): they render, so they need a display and OpenGL. On
// Linux they run under xvfb-run with Mesa (tests/CMakeLists.txt).

#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "maplibre_provider.hpp"
#include "mov/app/app_services.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/catalog_startup.hpp"
#include "mov/app/first_run.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/refresh_outcome.hpp"
#include "mov/app/refresh_toasts.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/plain_text.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/qml_warnings.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/app_identity.hpp"
#include "mov/ui/application.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/station_ref.hpp"

using namespace std::chrono_literals;

namespace {

// The background colour of tests/fixtures/ui/background-style.json.
const QColor fixture_background{0x12, 0xab, 0x34};

// Loads the composition root's main window and waits until it is exposed.
// The caller holds a mov::test::QmlWarnings on root.engine(), so every QML
// warning fails the test.
QQuickWindow& load_main_window(mov::ui::CompositionRoot& root,
                               const QVariantMap& properties = {}) {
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

// A pixel of the map area: the top bar and the attribution sit at the edges.
QColor map_area_pixel(QQuickWindow& window) {
  const QImage image = window.grabWindow();
  return image.pixelColor(image.width() / 2, image.height() / 2);
}

// Waits until the window's frames have stopped changing for 1.5 s (the
// basemap's tiles, labels and fades are in), for at most `timeout`. Returns
// whether they settled.
bool wait_for_settled_frames(QQuickWindow& window,
                             const std::chrono::milliseconds timeout) {
  constexpr auto quiet = 1500ms;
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
  return QStringList(static_cast<qsizetype>(mov::view::every_basemap.size()),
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
TEST_CASE("The main window renders its map with MapLibre") {
  mov::test::require_maplibre_provider();

  const mov::test::ScratchDir dir;
  mov::ui::CompositionRoot root{
      mov::app::AppServicesOptions::in_directory(dir.path())};
  const mov::test::QmlWarnings warnings{root.engine()};
  const QString style =
      QUrl::fromLocalFile(
          QString::fromStdString(
              mov::test::fixture("ui/background-style.json").generic_string()))
          .toString();
  QQuickWindow& window = load_main_window(
      root, {{QStringLiteral("basemapStyles"), every_basemap(style)}});
  // One main window per root.
  const auto again = root.load_main_window();
  REQUIRE_FALSE(again.has_value());
  CHECK(again.error().contains(QStringLiteral("loaded already")));
  wait_for_map(window);
  // Main.qml reports the view once the map is ready: the camera has one
  // without a pan.
  CHECK(mov::test::drive_until(
      [&root] { return root.state().mapCamera()->current().has_value(); }, 5s));

  // Sample from mapReady on. With this static style MapLibre draws the
  // colour on its first frames, but the re-render the Location plugin
  // schedules 250 ms after the map is fully loaded leaves the map area blank
  // (Map's #e6e6e6 background); the OpenFreeMap basemap does not do this.
  // Seen with MapLibre Native Qt c3485f3a; to investigate (and report
  // upstream) with the map-shell work. Polling catches the drawn frames.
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
  mov::ui::CompositionRoot root{std::move(options)};
  REQUIRE(*log != nullptr);
  const mov::test::QmlWarnings warnings{root.engine()};
  const QString style =
      QUrl::fromLocalFile(
          QString::fromStdString(
              mov::test::fixture("ui/background-style.json").generic_string()))
          .toString();
  const auto loaded = root.load_main_window(
      {{QStringLiteral("basemapStyles"), every_basemap(style)}});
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
      mov::app::AppServicesOptions::in_directory(dir.path())};
  const mov::test::QmlWarnings warnings{root.engine()};
  const QString style =
      QUrl::fromLocalFile(
          QString::fromStdString(
              mov::test::fixture("ui/background-style.json").generic_string()))
          .toString();
  const QQuickWindow* const window = &load_main_window(
      root, {{QStringLiteral("basemapStyles"), every_basemap(style)}});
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

// Decision S10 over the whole window, the map and the closed About dialog
// included: no text item, ours or a control's own, shows markup.
TEST_CASE("Every text in the main window is plain text") {
  mov::test::require_maplibre_provider();

  const mov::test::ScratchDir dir;
  mov::ui::CompositionRoot root{
      mov::app::AppServicesOptions::in_directory(dir.path())};
  const mov::test::QmlWarnings warnings{root.engine()};
  const QString style =
      QUrl::fromLocalFile(
          QString::fromStdString(
              mov::test::fixture("ui/background-style.json").generic_string()))
          .toString();
  const QQuickWindow* const window = &load_main_window(
      root, {{QStringLiteral("basemapStyles"), every_basemap(style)}});
  wait_for_map(*window);
  const QStringList offenders =
      mov::test::non_plain_text_items(*window, *window);
  INFO(offenders.join(u'\n').toStdString());
  CHECK(offenders.isEmpty());
}

// Saves build/<preset>/tests/ui/screenshots/ for a human to look at:
// - main-window.png: the light theme on a first run: the shell's top row,
//   the Data tab with each network's counts in view, the first-run card;
// - main-window-dark.png: the dark theme once the card is dismissed, a
//   station selected (the Details frame) and a toast shown.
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
  mov::ui::CompositionRoot root{std::move(options)};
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
  if (not wait_for_settled_frames(window, 20s)) {
    WARN("The map was still changing after 20 s");
  }
  WARN("Screenshot: "
       << save_screenshot(window, "main-window-dark.png").toStdString());
}
