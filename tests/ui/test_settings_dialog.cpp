// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Settings dialog and the release notes (src/ui/qml/SettingsDialog.qml,
// ReleaseNotesDialog.qml; docs/gui-design.md §4.10, §4.11) on the Shell
// over the composition's AppState, its network a FakeTransport: the
// section openAt shows, settings that reach the store, the tile cache's
// Clear, the update switch, the Mapbox token and its fallback (§5.1), and
// release notes with markup shown as plain text (B23), from the update
// toast's Details.

#include <QByteArray>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QString>
#include <QUrl>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>

#include "control_checklist.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/comparison_card.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/map_settings.hpp"
#include "mov/app/mapbox_setting.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/pair_picker.hpp"
#include "mov/app/release_check.hpp"
#include "mov/app/settings_page.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/basemap.hpp"
#include "shell_rig.hpp"

using namespace mov::test;
using namespace std::chrono_literals;

namespace {

/// Release notes with markup that rich text would render: a bold tag, a
/// link, an entity and an image.
constexpr const char* markup_notes =
    R"(<b>Bold</b> <a href=\"https://example.com\">link</a> &amp; <img src=\"x.png\">)";
/// The same text as it reaches the label, JSON escapes undone.
const QString markup_text = QStringLiteral(
    R"(<b>Bold</b> <a href="https://example.com">link</a> &amp; <img src="x.png">)");

/// GitHub's answer naming `tag`.
ShellAnswers latest_release(const std::string& tag) {
  return [tag](const providers::HttpRequest&) {
    const std::string body =
        R"({"tag_name":")" + tag +
        R"(","html_url":"https://github.com/zcobell/MetOceanViewer/releases/tag/)" +
        tag + R"(","body":")" + markup_notes + R"("})";
    return providers::FakeResponse{
        .what = providers::FakeAnswer{.status = 200,
                                      .body = QByteArray::fromStdString(body)}};
  };
}

/// Waits until `item`'s layout has settled: a page's layouts place their items
/// at the frame after the dialog opens.
void wait_laid_out(const QQuickItem& item) {
  QPointF last{-1, -1};
  int unchanged = 0;
  static_cast<void>(drive_until(
      [&] {
        const QPointF at =
            item.mapToScene(QPointF{item.width() / 2, item.height() / 2});
        unchanged = at == last and item.width() > 0 ? unchanged + 1 : 0;
        last = at;
        return unchanged >= 3;
      },
      2s));
}

void click_laid_out(QuickHarness& harness, QQuickItem& item) {
  wait_laid_out(item);
  harness.click(item);
}

/// Scrolls `page` until `item`, on it, shows whole.
void scroll_to(QQuickItem& page, const QQuickItem& item) {
  wait_laid_out(item);
  const double below =
      item.mapToItem(&page, QPointF{0, item.height()}).y() - page.height();
  if (below > 0) {
    page.setProperty("contentY", page.property("contentY").toDouble() + below);
  }
}

void open_at(QObject& dialog, const char* section) {
  REQUIRE(QMetaObject::invokeMethod(
      &dialog, "openAt", Q_ARG(QString, QString::fromLatin1(section))));
  REQUIRE(wait_until_opened(dialog));
}

}  // namespace

TEST_CASE("Settings opens at the section asked for", "[ui][settings]") {
  const ScratchDir dir;
  const ShellRig rig{dir.path()};
  QObject* const dialog = popup_named(rig.harness, "settingsDialog");
  open_at(*dialog, "updates");
  CHECK(item_named(rig.harness, "settingsRail")->property("currentIndex") == 4);
  CHECK(item_named(rig.harness, "updatesPage")->isVisible());
  CHECK_FALSE(item_named(rig.harness, "appearancePage")->isVisible());
  const QString tree = rig.harness.accessibility_tree();
  CHECK(tree.contains(QStringLiteral("Dialog \"Settings\"")));
  CHECK(tree.contains(QStringLiteral("\"Check for updates\"")));
  CHECK(rig.harness.non_plain_text().isEmpty());
  REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
  REQUIRE(wait_until_closed(*dialog));
  open_at(*dialog, "");
  CHECK(item_named(rig.harness, "settingsRail")->property("currentIndex") == 0);
}

TEST_CASE("Settings' controls write the settings", "[ui][settings]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QObject* const dialog = popup_named(rig.harness, "settingsDialog");
  const mov::app::ReleaseCheck* const check = rig.state().releaseCheck();

  SECTION("the update switch") {
    open_at(*dialog, "updates");
    CHECK(check->enabled());  // decision 76: on from the first launch
    click_laid_out(rig.harness, *item_named(rig.harness, "updatesToggle"));
    CHECK_FALSE(check->enabled());
  }
  SECTION("Reduce motion") {
    open_at(*dialog, "appearance");
    CHECK_FALSE(rig.state().appearance()->reduceMotion());  // decision 147
    click_laid_out(rig.harness, *item_named(rig.harness, "reduceMotionToggle"));
    CHECK(rig.state().appearance()->reduceMotion());
  }
  SECTION("Satellite's labels, while Satellite is picked") {
    mov::app::MapSettings& map = *rig.state().mapSettings();
    open_at(*dialog, "map");
    QQuickItem* const labels = item_named(rig.harness, "satelliteLabelsBox");
    CHECK(labels->property("text").toString() ==
          QStringLiteral("Labels on satellite"));
    CHECK(labels->property("checked").toBool());  // decision 162: on at first
    CHECK_FALSE(labels->isEnabled());
    map.chooseIndex(mov::app::MapSettings::satelliteRow());
    CHECK(labels->isEnabled());
    click_laid_out(rig.harness, *labels);
    CHECK_FALSE(map.satelliteLabels());
    // Turned on in the map's menu, they are on here.
    map.setSatelliteLabels(true);
    CHECK(labels->property("checked").toBool());
  }
  SECTION("the tile cache's Clear: at once, and says when it is done") {
    using Clear = mov::app::SettingsPage::TileCacheClear;
    const mov::app::SettingsPage& page = *rig.state().settingsPage();
    open_at(*dialog, "map");
    QQuickItem* const clear = item_named(rig.harness, "clearTileCacheButton");
    scroll_to(*item_named(rig.harness, "mapPage"), *clear);
    click_laid_out(rig.harness, *clear);
    CHECK(page.tileCacheClear() == Clear::Clearing);
    CHECK_FALSE(clear->isEnabled());
    REQUIRE(mov::test::drive_until(
        [&page] { return page.tileCacheClear() == Clear::Cleared; }, 30s));
    CHECK(clear->isEnabled());
    CHECK(rig.harness.accessibility_tree().contains(
        QStringLiteral("The tile cache was cleared.")));
  }
  SECTION("the theme") {
    open_at(*dialog, "appearance");
    QQuickItem* const theme = item_named(rig.harness, "themeControl");
    REQUIRE(QMetaObject::invokeMethod(theme, "activated", Q_ARG(int, 2)));
    CHECK(rig.state().appearance()->theme() ==
          mov::app::Appearance::Theme::Dark);
  }
}

// Decision 120: the units and the zone are one setting, applied at once to
// what Details shows; the quick menu on the chart's units line edits the
// same setting.
TEST_CASE("Settings' units and zone apply at once", "[ui][settings]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QObject* const dialog = popup_named(rig.harness, "settingsDialog");
  const mov::app::DisplaySetting& display = *rig.state().displaySetting();
  open_at(*dialog, "units");
  CHECK(item_named(rig.harness, "unitsPage")->isVisible());
  const QString tree = rig.harness.accessibility_tree();
  INFO(tree.toStdString());
  CHECK(tree.contains(QStringLiteral("\"Units\"")));
  CHECK(tree.contains(QStringLiteral("\"Time zone\"")));
  CHECK_FALSE(tree.contains(QStringLiteral("Default")));

  SECTION("the units") {
    QQuickItem* const units = item_named(rig.harness, "unitsControl");
    REQUIRE(QMetaObject::invokeMethod(units, "activated", Q_ARG(int, 1)));
    CHECK(display.unitIndex() == 1);
  }
  SECTION("the zone") {
    REQUIRE(drive_until([&display] { return display.zoneNames().size() > 2; },
                        10s));
    const auto utc =
        static_cast<int>(display.zoneNames().indexOf(QStringLiteral("UTC")));
    REQUIRE(utc >= 0);
    QQuickItem* const zone = item_named(rig.harness, "zonePicker");
    REQUIRE(QMetaObject::invokeMethod(zone, "activated", Q_ARG(int, utc)));
    CHECK(display.zoneName() == QStringLiteral("UTC"));
    CHECK(display.quickZoneNames().at(display.quickZoneIndex()) ==
          QStringLiteral("UTC"));
  }
  SECTION("how far a run's gauge can be") {
    QObject* const field = item_named(rig.harness, "pairingTolerance");
    REQUIRE(QMetaObject::invokeMethod(field, "typed",
                                      Q_ARG(QString, QStringLiteral("250"))));
    CHECK(rig.state().settingsPage()->pairingTolerance() == 250);
    // The open session goes with it.
    CHECK(rig.state().comparisonCard()->pairs()->tolerance() == 250);
    CHECK(field->property("value").toString() == QStringLiteral("250"));
  }
  SECTION("the quick menu's choice shows here") {
    rig.state().displaySetting()->chooseUnits(1);
    CHECK(item_named(rig.harness, "unitsControl")
              ->property("currentIndex")
              .toInt() == 1);
  }
}

TEST_CASE("Settings says that no release is newer", "[ui][settings]") {
  const ScratchDir dir;
  ShellRig rig{dir.path(), ShellWindow::usual, latest_release("v4.5.1")};
  mov::app::ReleaseCheck& check = *rig.state().releaseCheck();
  check.checkNow();
  REQUIRE(drive_until([&check] { return not check.checking(); }, 30s));
  open_at(*popup_named(rig.harness, "settingsDialog"), "updates");
  // Most builds that run this test are no release, so not "up to date".
  CHECK(rig.harness.accessibility_tree().contains(
      check.runsRelease() ? QStringLiteral("Up to date; checked ")
                          : QStringLiteral("No newer release; checked ")));
}

TEST_CASE("Release notes with markup are shown as plain text",
          "[ui][settings][regression][B23]") {
  const ScratchDir dir;
  // Newer than any running version.
  ShellRig rig{dir.path(), ShellWindow::usual, latest_release("v99.0.0")};
  mov::app::ReleaseCheck& check = *rig.state().releaseCheck();
  check.checkNow();
  REQUIRE(drive_until([&check] { return not check.checking(); }, 30s));
  mov::app::NotificationListModel& toasts = *rig.state().notifications();
  REQUIRE(toasts.rowCount({}) == 1);
  toasts.act(0, 0);  // Details
  QObject* const notes = popup_named(rig.harness, "releaseNotesDialog");
  REQUIRE(wait_until_opened(*notes));
  CHECK(notes->property("title").toString() ==
        QStringLiteral("Version 99.0.0"));
  const QQuickItem* const label = item_named(rig.harness, "releaseNotes");
  CHECK(label->property("text").toString() == markup_text);
  // Shown as written: every text item plain, the markup read out as text.
  CHECK(rig.harness.non_plain_text().isEmpty());
  CHECK(rig.harness.accessibility_tree().contains(
      QStringLiteral("StaticText \"<b>Bold</b> <a href=")));

  click_laid_out(rig.harness, *item_named(rig.harness, "downloadButton"));
  CHECK(rig.counter("linkRequests") == 1);
  CHECK(rig.shell().property("lastLink").toUrl() ==
        QUrl{QStringLiteral(
            "https://github.com/zcobell/MetOceanViewer/releases/tag/v99.0.0")});
}

// The map's own picker has no room to say why a Mapbox style is not shown.
TEST_CASE("The toast of a Mapbox pick without a token opens Settings › Map",
          "[ui][settings][mapbox]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QObject* const dialog = popup_named(rig.harness, "settingsDialog");
  mov::app::NotificationListModel& toasts = *rig.state().notifications();
  rig.state().mapSettings()->choose(mov::view::Basemap::mapbox_satellite);
  REQUIRE(drive_until([&toasts] { return toasts.rowCount({}) == 1; }, 10s));
  CHECK_FALSE(dialog->property("opened").toBool());
  toasts.act(0, 1);
  REQUIRE(wait_until_opened(*dialog));
  CHECK(item_named(rig.harness, "mapboxTokenField")->isVisible());
}

TEST_CASE("Settings › Map keeps the Mapbox token and offers the way back",
          "[ui][settings][mapbox]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QObject* const dialog = popup_named(rig.harness, "settingsDialog");
  mov::app::MapboxSetting& mapbox = *rig.state().mapbox();
  mov::app::MapSettings& map = *rig.state().mapSettings();

  // A Mapbox pick with no token: the page says so, with the way back.
  map.choose(mov::view::Basemap::mapbox);
  open_at(*dialog, "map");
  REQUIRE(drive_until(
      [&mapbox] {
        return mapbox.state() == mov::app::MapboxSetting::State::Absent;
      },
      10s));
  QQuickItem* const fallback = item_named(rig.harness, "mapboxFallback");
  CHECK(fallback->isVisible());
  QQuickItem* const message = item_named(rig.harness, "mapboxTokenMessage");
  CHECK(message->property("text").toString() ==
        QStringLiteral("No token is stored."));

  // A secret token is refused, and stays in the field to be corrected.
  QQuickItem* const field = item_named(rig.harness, "mapboxTokenField");
  REQUIRE(field->setProperty("text", QStringLiteral("sk.ui-test")));
  REQUIRE(QMetaObject::invokeMethod(
      item_named(rig.harness, "saveMapboxTokenButton"), "click"));
  CHECK(field->property("text").toString() == QStringLiteral("sk.ui-test"));
  CHECK(message->property("text").toString().startsWith(
      QStringLiteral("That is a secret token (sk.)")));

  // A token saved: through the SecretStore (here its file), never shown.
  REQUIRE(field->setProperty("text", QStringLiteral("pk.ui-test")));
  REQUIRE(QMetaObject::invokeMethod(
      item_named(rig.harness, "saveMapboxTokenButton"), "click"));
  REQUIRE(drive_until([&mapbox] { return mapbox.usable().has_value(); }, 10s));
  CHECK(field->property("text").toString().isEmpty());
  CHECK(map.shown() == mov::view::Basemap::mapbox);
  CHECK_FALSE(fallback->isVisible());
  const QString said = message->property("text").toString();
  CHECK(said.startsWith(QStringLiteral("A token is kept in")));
  CHECK_FALSE(said.contains(QStringLiteral("pk.")));
  CHECK_FALSE(
      rig.harness.accessibility_tree().contains(QStringLiteral("pk.ui-test")));

  // Removed: the theme's OpenFreeMap basemap again, and the way back.
  REQUIRE(QMetaObject::invokeMethod(
      item_named(rig.harness, "removeMapboxTokenButton"), "click"));
  REQUIRE(drive_until(
      [&mapbox] {
        return mapbox.state() == mov::app::MapboxSetting::State::Absent;
      },
      10s));
  CHECK(map.shown() == mov::view::Basemap::positron);
  REQUIRE(fallback->isVisible());
  REQUIRE(QMetaObject::invokeMethod(
      item_named(rig.harness, "useOpenFreeMapButton"), "click"));
  CHECK(rig.state().settingsPage()->basemapIndex() == 0);
  CHECK_FALSE(map.fallback());
  CHECK(rig.harness.non_plain_text().isEmpty());
}
