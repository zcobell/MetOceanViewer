// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The shell over the map (src/ui/qml/Shell.qml; docs/gui-design.md §6.6),
// on the composition's AppState in a scratch directory, without the map:
// Tab order across the shell, the commands' keys, the rail and its panel,
// the Data tab's rows bound to StationLayers, the Details frame, and the
// first-run card, whose dismissal is remembered in the settings file.

#include <QAccessible>
#include <QAccessibleInterface>
#include <QByteArray>
#include <QGuiApplication>
#include <QObject>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <variant>

#include "control_checklist.hpp"
#include "mov/app/app_services.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/first_run.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/application.hpp"
#include "mov/view/network_rows.hpp"
#include "mov/view/station_ref.hpp"

using namespace mov::test;
using mov::core::StationType;
using mov::core::provider::Coops;

namespace {

/// The Shell as Main.qml places it, with `quits` counting the Quit
/// command and `fallback` standing in for the map.
const QByteArray shell_in_window = R"(
import QtQuick
import MetOceanViewer
Shell {
    id: shell
    property int quits: 0
    width: 1280
    height: 800
    focusFallback: fallback
    onQuitRequested: shell.quits += 1
    Item {
        id: fallback
        objectName: "fallback"
    }
}
)";

/// The composition's objects in `dir` and the Shell over its AppState.
/// The harness goes first, and the shell with it.
struct ShellRig {
  explicit ShellRig(const std::filesystem::path& dir)
      : root{mov::app::AppServicesOptions::in_directory(dir)} {
    static_cast<void>(require_loaded(harness.load_source(
        shell_in_window,
        {{QStringLiteral("appState"),
          QVariant::fromValue(static_cast<QObject*>(&root.state()))}})));
    REQUIRE(harness.show());
  }

  [[nodiscard]] QObject& shell() const { return harness.root(); }
  [[nodiscard]] mov::app::AppState& state() { return root.state(); }

  mov::ui::CompositionRoot root;
  QuickHarness harness;
};

/// The name screen readers hear for the item with the active focus.
QString focused_name(const QuickHarness& harness) {
  QQuickItem* const focused = harness.window().activeFocusItem();
  REQUIRE(focused != nullptr);
  QAccessibleInterface* const node =
      QAccessible::queryAccessibleInterface(focused);
  REQUIRE(node != nullptr);
  return node->text(QAccessible::Name);
}

/// The names Tab reaches from the window's first focusable item, `count` of
/// them.
QStringList tab_through(QuickHarness& harness, int count) {
  QStringList names;
  for (int i = 0; i < count; ++i) {
    tab(harness);
    names.push_back(focused_name(harness));
  }
  return names;
}

/// A shell command (ShellActions) by its property name.
QObject* command(const ShellRig& rig, const char* name) {
  auto* const actions = rig.shell().property("actions").value<QObject*>();
  REQUIRE(actions != nullptr);
  auto* const found = actions->property(name).value<QObject*>();
  INFO("command " << name);
  REQUIRE(found != nullptr);
  return found;
}

/// The four CO-OPS stations of mov/test/catalogs.hpp as an installed layer.
mov::app::SharedLayer<Coops> four_coops_layer() {
  auto read = mov::io::parse_station_catalog(
      catalog_text("noaa_coops", four_coops_stations),
      mov::core::Time{std::chrono::sys_days{std::chrono::year{2030} / 1 / 1}},
      {});
  REQUIRE(read.has_value());
  auto* const catalog = std::get_if<mov::io::Catalog<Coops>>(&read->value);
  REQUIRE(catalog != nullptr);
  auto built = mov::app::build_layer<Coops>(
      std::make_shared<const mov::io::Catalog<Coops>>(std::move(*catalog)));
  REQUIRE(built.has_value());
  return *std::move(built);
}

/// The Data tab's row `index` (StationTypeListModel's order).
QQuickItem* network_row(const QuickHarness& harness, int index) {
  return item_named(harness, ("networkRow" + std::to_string(index)).c_str());
}

/// The switch of a type row, or the eye of a provider row.
QQuickItem* row_control(const QQuickItem& row, const char* name) {
  auto* const control = row.findChild<QQuickItem*>(QString::fromLatin1(name));
  INFO("control " << name);
  REQUIRE(control != nullptr);
  return control;
}

/// The rows of StationTypeListModel, by its order (view::network_rows).
enum Row : int {
  coops = 0,
  coops_water_level = 1,
  coops_met = 2,
  coops_air_gap = 3,
  coops_predictions = 4,
  usgs = 5,
  ndbc = 7,
};

}  // namespace

TEST_CASE("Tab goes through the shell in reading order", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  const QStringList order{
      // Top row: brand card, search, global actions.
      QStringLiteral("Menu"),
      QStringLiteral("Search stations"),
      QStringLiteral("Use dark theme"),
      QStringLiteral("Help"),
      QStringLiteral("Settings"),
      // The rail: one stop, the current tab.
      QStringLiteral("Data"),
      // The Data panel.
      QStringLiteral("Hide panel"),
      QStringLiteral("Show NOAA CO-OPS stations"),
      QStringLiteral("Water level"),
      QStringLiteral("Meteorological"),
      QStringLiteral("Air gap"),
      QStringLiteral("Tide predictions"),
      QStringLiteral("Show USGS stations"),
      QStringLiteral("Stream gauges"),
      QStringLiteral("Show NDBC stations"),
      QStringLiteral("Buoys"),
      QStringLiteral("Fixed stations"),
      // Add data is disabled until G13: skipped. The first-run card.
      QStringLiteral("Update settings"),
      QStringLiteral("Dismiss"),
  };

  SECTION("forward, round to the start") {
    CHECK(tab_through(rig.harness, static_cast<int>(order.size()) + 1) ==
          order + QStringList{order.front()});
  }

  SECTION("backward from the start") {
    tab(rig.harness);
    REQUIRE(focused_name(rig.harness) == order.front());
    backtab(rig.harness);
    CHECK(focused_name(rig.harness) == order.back());
  }

  SECTION("the Details frame comes after the panel") {
    const auto id = mov::core::StationId<Coops>::make("8729840");
    REQUIRE(id.has_value());
    rig.state().selection()->select(mov::view::CatalogRef<Coops>{.id = *id});
    const QStringList names =
        tab_through(rig.harness, static_cast<int>(order.size()) + 1);
    CHECK(names.at(order.indexOf(QStringLiteral("Fixed stations")) + 1) ==
          QStringLiteral("Close details"));
  }
}

TEST_CASE("The shell's accessibility tree", "[ui][shell]") {
  const ScratchDir dir;
  const ShellRig rig{dir.path()};
  // The application's name as the tests run it.
  const std::string app =
      QGuiApplication::applicationDisplayName().toStdString();
  CHECK(
      rig.harness.accessibility_tree().toStdString() ==
      "Window \"\"\n"
      "  StaticText \"" +
          app +
          "\"\n"
          "  Button \"Menu\"\n"
          "  EditableText \"Search stations\"\n"
          "  Button \"Use dark theme\"\n"
          "  Button \"Help\"\n"
          "  Button \"Settings\"\n"
          "  PageTabList \"Panels\"\n"
          "    PageTab \"Data\" checked selected\n"
          "    PageTab \"Query\"\n"
          "  Pane \"Data\"\n"
          "    Button \"Hide panel\"\n"
          "    Heading \"Observation networks\"\n"
          "    Button \"Show NOAA CO-OPS stations\"\n"
          "    Switch \"Water level\" checked\n"
          "    Switch \"Meteorological\" checked\n"
          "    Switch \"Air gap\" checked\n"
          "    Switch \"Tide predictions\"\n"
          "    Button \"Show USGS stations\" checked\n"
          "    Switch \"Stream gauges\" checked\n"
          "    Button \"Show NDBC stations\" checked\n"
          "    Switch \"Buoys\" checked\n"
          "    Switch \"Fixed stations\" checked\n"
          "    Heading \"Projects\"\n"
          "    StaticText \"Bring your own data\"\n"
          "    StaticText \"Station netCDF and IMEDS files. Drop them here or "
          "anywhere on the map.\"\n"
          "    Button \"Add data…\" disabled\n"
          "  Pane \"Welcome to " +
          app +
          "\"\n"
          "    StaticText \"Two ways to start. You can do both.\"\n"
          "    StaticText \"Pick a station\"\n"
          "    StaticText \"Click a gauge or buoy on the map, or search with "
          "Ctrl+K. Its data loads in the Details panel.\"\n"
          "    StaticText \"Add your data\"\n"
          "    StaticText \"Station netCDF and IMEDS files. Drop them on the "
          "map, or use Add data in the Data tab.\"\n"
          "    StaticText \"" +
          app +
          " checks for a new version each time it starts.\"\n"
          "    Button \"Update settings\"\n"
          "    Button \"Dismiss\"\n");
}

TEST_CASE("Each command has its keys, and only the built ones are enabled",
          "[ui][shell]") {
  const ScratchDir dir;
  const ShellRig rig{dir.path()};
  struct Case {
    const char* name;
    const char* keys;
    bool enabled;
  };
  for (const Case& c : {
           Case{.name = "search", .keys = "Ctrl+K", .enabled = true},
           Case{.name = "addData", .keys = "Ctrl+Shift+O", .enabled = false},
           Case{.name = "settings", .keys = "Ctrl+,", .enabled = true},
           Case{.name = "quit", .keys = "Ctrl+Q", .enabled = true},
           Case{.name = "newSession", .keys = "Ctrl+N", .enabled = false},
           Case{.name = "openSession", .keys = "Ctrl+O", .enabled = false},
           Case{.name = "saveSession", .keys = "Ctrl+S", .enabled = false},
           Case{.name = "saveSessionAs",
                .keys = "Ctrl+Shift+S",
                .enabled = false},
           Case{.name = "openRecent", .keys = "", .enabled = false},
           Case{.name = "importLegacySession", .keys = "", .enabled = false},
           Case{.name = "exportData", .keys = "", .enabled = false},
           Case{.name = "checkForUpdates", .keys = "", .enabled = false},
           Case{.name = "about", .keys = "", .enabled = true},
       }) {
    INFO("command " << c.name);
    const QObject* const found = command(rig, c.name);
    CHECK(found->property("keys").toString() == QString::fromLatin1(c.keys));
    CHECK(found->property("enabled").toBool() == c.enabled);
  }
}

TEST_CASE("The commands' keys", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  QObject* const settings = popup_named(harness, "settingsDialog");

  SECTION("Ctrl K focuses the search field") {
    harness.press_key(Qt::Key_K, Qt::ControlModifier);
    const QQuickItem* const search = item_named(harness, "searchField");
    CHECK(search->hasActiveFocus());
    CHECK(search->property("focusReason").toInt() == Qt::ShortcutFocusReason);
  }

  SECTION("Ctrl , opens Settings, and Escape closes it") {
    harness.press_key(Qt::Key_K, Qt::ControlModifier);
    harness.press_key(Qt::Key_Comma, Qt::ControlModifier);
    REQUIRE(wait_until_opened(*settings));
    harness.press_key(Qt::Key_Escape);
    REQUIRE(wait_until_closed(*settings));
    // The focus is back where it was.
    CHECK(item_named(harness, "searchField")->hasActiveFocus());
  }

  SECTION("Ctrl Q asks to quit") {
    harness.press_key(Qt::Key_Q, Qt::ControlModifier);
    CHECK(rig.shell().property("quits").toInt() == 1);
  }

  SECTION("the keys of commands not built yet do nothing") {
    tab(harness);
    const QString before = focused_name(harness);
    for (const auto& [key, modifiers] :
         {std::pair{Qt::Key_O, Qt::ControlModifier | Qt::ShiftModifier},
          std::pair{Qt::Key_N, Qt::KeyboardModifiers{Qt::ControlModifier}},
          std::pair{Qt::Key_O, Qt::KeyboardModifiers{Qt::ControlModifier}},
          std::pair{Qt::Key_S, Qt::KeyboardModifiers{Qt::ControlModifier}},
          std::pair{Qt::Key_S, Qt::ControlModifier | Qt::ShiftModifier}}) {
      harness.press_key(key, modifiers);
    }
    CHECK(focused_name(harness) == before);
    CHECK_FALSE(settings->property("visible").toBool());
    CHECK(rig.shell().property("quits").toInt() == 0);
  }
}

TEST_CASE("The brand menu holds the commands and runs them", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  const QQuickItem* const button = item_named(harness, "menuButton");
  QObject* const menu = popup_named(harness, "brandMenu");
  open_from_keyboard(harness, *button, *menu);
  check_drawn_in_window(harness, *menu);
  CHECK(harness.accessibility_tree().contains(
      QStringLiteral("  PopupMenu \"\" focused\n"
                     "    MenuItem \"New session\" disabled\n"
                     "    MenuItem \"Open session…\" disabled\n"
                     "    MenuItem \"Open recent\" disabled\n"
                     "    MenuItem \"Save session\" disabled\n"
                     "    MenuItem \"Save session as…\" disabled\n"
                     "    Separator \"\"\n"
                     "    MenuItem \"Add data…\" disabled\n"
                     "    MenuItem \"Import legacy session (.mvs)…\" disabled\n"
                     "    MenuItem \"Export\" disabled\n"
                     "    Separator \"\"\n"
                     "    MenuItem \"Settings\"\n"
                     "    MenuItem \"Check for updates\" disabled\n"
                     "    MenuItem \"About ") +
      QGuiApplication::applicationDisplayName() +
      QStringLiteral("\"\n"
                     "    Separator \"\"\n"
                     "    MenuItem \"Quit\"\n")));

  SECTION("Escape closes it, the focus back on the menu button") {
    harness.press_key(Qt::Key_Escape);
    REQUIRE(wait_until_closed(*menu));
    CHECK(button->hasActiveFocus());
  }

  SECTION(
      "Settings opens its dialog, which gives the focus back to the "
      "menu button") {
    // Down reaches the first enabled row, Settings.
    harness.press_key(Qt::Key_Down);
    harness.press_key(Qt::Key_Return);
    QObject* const settings = popup_named(harness, "settingsDialog");
    REQUIRE(wait_until_opened(*settings));
    CHECK_FALSE(menu->property("visible").toBool());
    harness.press_key(Qt::Key_Escape);
    REQUIRE(wait_until_closed(*settings));
    CHECK(button->hasActiveFocus());
  }

  SECTION("Quit asks to quit") {
    // Settings, About, Quit: Down skips the disabled rows.
    for (int row = 0; row < 3; ++row) {
      harness.press_key(Qt::Key_Down);
    }
    harness.press_key(Qt::Key_Return);
    CHECK(rig.shell().property("quits").toInt() == 1);
  }
}

TEST_CASE("The rail switches the panel, and hides it", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  QObject* const rail = item_named(harness, "rail");
  QQuickItem* const data = container_item(*rail, 0);
  QQuickItem* const query = container_item(*rail, 1);
  const QQuickItem* const panel = item_named(harness, "sidePanel");
  REQUIRE(panel->isVisible());
  CHECK(panel->property("title").toString() == QStringLiteral("Data"));

  harness.click(*query);
  CHECK(panel->isVisible());
  CHECK(panel->property("title").toString() == QStringLiteral("Query"));
  CHECK(item_named(harness, "queryPlaceholder")->isVisible());

  // The current tab again hides the panel; any tab shows it.
  harness.click(*query);
  CHECK_FALSE(panel->isVisible());
  harness.click(*data);
  CHECK(panel->isVisible());
  CHECK(panel->property("title").toString() == QStringLiteral("Data"));

  // The hide button, from the keyboard: the focus goes to the current tab.
  QQuickItem* const hide = item_named(harness, "hidePanelButton");
  while (not hide->hasActiveFocus()) {
    tab(harness);
  }
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  CHECK_FALSE(panel->isVisible());
  CHECK(data->hasActiveFocus());
  CHECK(data->property("visualFocus").toBool());
}

TEST_CASE("The Data tab's rows show StationLayers and switch its types",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  mov::app::StationLayers& layers = *rig.state().stationLayers();
  const auto count_text = [&harness](int row) {
    return network_row(harness, row)->property("countText").toString();
  };

  // No layer and no view yet: no counts.
  CHECK(count_text(coops).isEmpty());
  CHECK(count_text(coops_water_level).isEmpty());

  // The CO-OPS layer, counted in a box round the Gulf coast's three
  // stations (Pensacola, Dauphin Island, Panama City; New York's air gap
  // station is outside).
  layers.install<Coops>(four_coops_layer());
  layers.set_count_box(degrees(-90.0, -84.0, 31.0, 29.0));
  CHECK(count_text(coops_water_level) == QStringLiteral("2 in view"));
  CHECK(count_text(coops_met) == QStringLiteral("1 in view"));
  CHECK(count_text(coops_air_gap) == QStringLiteral("0 in view"));
  // Off by default (decision 70), counted all the same.
  CHECK(count_text(coops_predictions) == QStringLiteral("1 in view"));
  // Drawn: the shown types' stations, each once.
  CHECK(count_text(coops) == QStringLiteral("2 in view"));
  // The others have no layer yet.
  CHECK(count_text(usgs).isEmpty());
  CHECK(count_text(ndbc).isEmpty());

  QQuickItem* const coops_eye =
      row_control(*network_row(harness, coops), "eye");
  QQuickItem* const predictions =
      row_control(*network_row(harness, coops_predictions), "typeSwitch");
  // Some CO-OPS types are shown, not all.
  CHECK_FALSE(coops_eye->property("checked").toBool());
  CHECK(coops_eye->property("glyph") ==
        QVariant{icon_glyph(harness, "visibility")});
  CHECK(accessible_description(*coops_eye) ==
        QStringLiteral("2 in view, some types shown"));
  CHECK(accessible_description(*predictions) == QStringLiteral("1 in view"));

  SECTION("a type's switch shows its type") {
    harness.click(*predictions);
    CHECK(layers.shown().contains(StationType::coops_predictions));
    CHECK(predictions->property("checked").toBool());
    // All CO-OPS types now: the eye is on, and Panama City is drawn.
    CHECK(coops_eye->property("checked").toBool());
    CHECK(count_text(coops) == QStringLiteral("3 in view"));
    harness.click(*predictions);
    CHECK_FALSE(layers.shown().contains(StationType::coops_predictions));
    CHECK_FALSE(predictions->property("checked").toBool());
  }

  SECTION("a provider's eye shows all its types, then none") {
    harness.click(*coops_eye);
    CHECK((layers.shown() &
           mov::view::types_of(mov::core::DataSource::noaa_coops)) ==
          mov::view::types_of(mov::core::DataSource::noaa_coops));
    CHECK(coops_eye->property("checked").toBool());
    harness.click(*coops_eye);
    CHECK((layers.shown() &
           mov::view::types_of(mov::core::DataSource::noaa_coops))
              .empty());
    CHECK_FALSE(coops_eye->property("checked").toBool());
    CHECK(coops_eye->property("glyph") ==
          QVariant{icon_glyph(harness, "visibility_off")});
    CHECK_FALSE(
        row_control(*network_row(harness, coops_water_level), "typeSwitch")
            ->property("checked")
            .toBool());
    CHECK(count_text(coops) == QStringLiteral("0 in view"));
  }

  SECTION("a change made elsewhere reaches the rows") {
    layers.set_shown(mov::core::TypeSet{});
    CHECK_FALSE(
        row_control(*network_row(harness, coops_water_level), "typeSwitch")
            ->property("checked")
            .toBool());
    CHECK_FALSE(coops_eye->property("checked").toBool());
  }
}

TEST_CASE("The Details frame shows while a station is selected",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  const QQuickItem* const frame = item_named(harness, "detailsFrame");
  CHECK_FALSE(frame->isVisible());
  const auto id = mov::core::StationId<Coops>::make("8729840");
  REQUIRE(id.has_value());
  mov::app::Selection& selection = *rig.state().selection();
  selection.select(mov::view::CatalogRef<Coops>{.id = *id});
  CHECK(frame->isVisible());
  // Its height leaves the map controls free (§5.6).
  CHECK(frame->y() + frame->height() <=
        rig.shell().property("height").toDouble() -
            token(harness, "detailsBottomClearance").toDouble());
  harness.click(*item_named(harness, "detailsCloseButton"));
  CHECK_FALSE(selection.active());
  CHECK_FALSE(frame->isVisible());
}

TEST_CASE("The first-run card shows until dismissed, and stays dismissed",
          "[ui][shell]") {
  const ScratchDir dir;
  {
    ShellRig rig{dir.path()};
    QuickHarness& harness = rig.harness;
    const QQuickItem* const card = item_named(harness, "welcomeCard");
    REQUIRE(card->isVisible());
    CHECK(item_named(harness, "updateNote")->isVisible());
    // Clear of the side panel.
    const QQuickItem* const panel = item_named(harness, "sidePanel");
    CHECK(card->x() >= panel->x() + panel->width());

    // Its link to the update setting opens Settings.
    harness.click(*item_named(harness, "updateSettingsButton"));
    QObject* const settings = popup_named(harness, "settingsDialog");
    REQUIRE(wait_until_opened(*settings));
    CHECK(settings->property("section").toString() ==
          QStringLiteral("updates"));
    harness.press_key(Qt::Key_Escape);
    REQUIRE(wait_until_closed(*settings));

    harness.click(*item_named(harness, "dismissButton"));
    CHECK_FALSE(card->isVisible());
    CHECK_FALSE(rig.state().firstRun()->shown());
    // The map takes the focus the Dismiss button had.
    CHECK(item_named(harness, "fallback")->hasActiveFocus());
  }
  // The next start reads the dismissal from the settings file, which the
  // composition wrote as it shut down.
  ShellRig again{dir.path()};
  QuickHarness& harness = again.harness;
  const QQuickItem* const card = item_named(harness, "welcomeCard");
  CHECK_FALSE(card->isVisible());

  // Help shows it again, and leaves the dismissal as it is.
  harness.click(*item_named(harness, "helpButton"));
  CHECK(card->isVisible());
  harness.click(*item_named(harness, "dismissButton"));
  CHECK_FALSE(card->isVisible());
  CHECK_FALSE(again.state().firstRun()->shown());
}

TEST_CASE("The first-run card's update note shows only while the check is on",
          "[ui][shell]") {
  const ScratchDir dir;
  write_bytes(dir / "settings.ini", "[updates]\nenabled=false\n");
  const ShellRig rig{dir.path()};
  CHECK(item_named(rig.harness, "welcomeCard")->isVisible());
  CHECK_FALSE(item_named(rig.harness, "updateNote")->isVisible());
}

TEST_CASE("The theme button switches between light and dark", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  QQuickItem* const button = item_named(harness, "themeButton");
  const mov::app::Appearance& appearance = *rig.state().appearance();
  REQUIRE_FALSE(appearance.dark());
  harness.click(*button);
  CHECK(appearance.dark());
  CHECK(appearance.theme() == mov::app::Appearance::Theme::Dark);
  CHECK(button->property("text").toString() ==
        QStringLiteral("Use light theme"));
  harness.click(*button);
  CHECK_FALSE(appearance.dark());
  CHECK(appearance.theme() == mov::app::Appearance::Theme::Light);
}
