// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The shell's commands (src/ui/qml/ShellActions.qml, Command.qml;
// docs/gui-design.md §6.6, decisions 63, 75, 101, 102): their keys, which
// are enabled, what each enabled one does, each key handled once, the
// brand menu, the help menu and the macOS menu bar holding them, and the
// keyboard shortcuts list built from them.

#include <QGuiApplication>
#include <QMetaObject>
#include <QObject>
#include <QQmlListReference>
#include <QQuickItem>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <functional>
#include <map>
#include <string>
#include <utility>

#include "../app/project_layer_fixtures.hpp"
#include "control_checklist.hpp"
#include "mov/app/first_run.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "shell_rig.hpp"
#include "station_rig.hpp"

using namespace mov::test;

namespace {

/// Triggers `command` as a menu row or a key would.
void trigger(QObject& command) {
  REQUIRE(QMetaObject::invokeMethod(&command, "trigger"));
}

/// Appends the texts in `item`, in visual order.
void append_texts(const QQuickItem& item, QStringList& texts) {
  if (is_text_item(item)) {
    texts.push_back(item.property("text").toString());
  }
  for (const QQuickItem* const child : item.childItems()) {
    append_texts(*child, texts);
  }
}

/// The texts the keyboard shortcuts list shows: a row's, what its keys do
/// then the keys, and a heading's.
QStringList shortcut_list(const QuickHarness& harness) {
  QStringList texts;
  append_texts(*item_named(harness, "shortcutList"), texts);
  return texts;
}

}  // namespace

TEST_CASE("Each command has its keys, and is enabled when it can do something",
          "[ui][shell]") {
  const ScratchDir dir;
  const ShellRig rig{dir.path()};
  struct Case {
    const char* name;
    const char* keys;
    bool enabled;
  };
  const std::map<QString, QObject*> commands = commands_of(actions_of(rig));
  // Written out: without a display Qt has the keys of Windows on macOS too.
#ifdef Q_OS_MACOS
  constexpr const char* refresh_keys = "Ctrl+R";  // Command and R
#else
  constexpr const char* refresh_keys = "F5";
#endif
  const auto cases = {
      Case{.name = "newSession", .keys = "Ctrl+N", .enabled = true},
      Case{.name = "openSession", .keys = "Ctrl+O", .enabled = true},
      Case{.name = "openRecent", .keys = "", .enabled = false},
      Case{.name = "clearRecent", .keys = "", .enabled = false},
      Case{.name = "saveSession", .keys = "Ctrl+S", .enabled = true},
      Case{.name = "saveSessionAs", .keys = "Ctrl+Shift+S", .enabled = true},
      Case{.name = "addData", .keys = "Ctrl+Shift+O", .enabled = true},
      Case{.name = "compareStations", .keys = "", .enabled = false},
      Case{.name = "refresh", .keys = refresh_keys, .enabled = false},
      Case{.name = "exportData", .keys = "", .enabled = false},
      Case{.name = "search", .keys = "Ctrl+K", .enabled = true},
      Case{.name = "settings", .keys = "Ctrl+,", .enabled = true},
      Case{.name = "showFirstRunCard", .keys = "", .enabled = true},
      Case{.name = "keyboardShortcuts", .keys = "", .enabled = true},
      Case{.name = "documentation", .keys = "", .enabled = true},
      Case{.name = "checkForUpdates", .keys = "", .enabled = true},
      Case{.name = "about", .keys = "", .enabled = true},
      Case{.name = "quit", .keys = "Ctrl+Q", .enabled = true},
  };
  CHECK(commands.size() == cases.size());
  for (const Case& c : cases) {
    INFO("command " << c.name);
    const QObject* const found = command(rig, c.name);
    CHECK(found->property("keys").toString() == QString::fromLatin1(c.keys));
    CHECK(found->property("enabled").toBool() == c.enabled);
  }
}

// chart-design §7.4: with a chart to export, or an export to cancel, and no
// save dialog open.
TEST_CASE("Export is enabled while there is a chart to export", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path(), ShellWindow::usual, mov::test::providers::answer};
  rig.state().stationLayers()->install<mov::core::provider::Coops>(
      four_coops_layer());
  const QObject& run = *command(rig, "exportData");
  const auto enabled = [&run] { return run.property("enabled").toBool(); };
  CHECK_FALSE(enabled());
  open_chart(rig, "8729840");
  CHECK(enabled());
  rig.state().selection()->clear();
  CHECK_FALSE(enabled());
}

TEST_CASE("Compare stations leads back to a set after Close", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path(), ShellWindow::usual, mov::test::providers::answer};
  rig.state().stationLayers()->install<mov::core::provider::Coops>(
      four_coops_layer());
  QObject& compare = *command(rig, "compareStations");
  mov::app::ComparePanel& panel = *rig.state().comparePanel();
  open_chart(rig, "8729840");
  panel.setComparing(true);
  CHECK_FALSE(compare.property("enabled").toBool());
  panel.addCandidate();
  panel.close();
  const QQuickItem& card = *item_named(rig.harness, "detailsFrame");
  CHECK_FALSE(card.isVisible());
  REQUIRE(compare.property("enabled").toBool());
  REQUIRE(QMetaObject::invokeMethod(&compare, "trigger"));
  CHECK(panel.comparing());
  CHECK(card.isVisible());
}

TEST_CASE("ShellActions.all holds every command, in the brand menu's order",
          "[ui][shell]") {
  const ScratchDir dir;
  const ShellRig rig{dir.path()};
  const std::map<QString, QObject*> commands = commands_of(actions_of(rig));
  QStringList listed;
  const QQmlListReference all{&actions_of(rig), "all"};
  REQUIRE(all.isValid());
  for (qsizetype i = 0; i < all.count(); ++i) {
    listed.push_back(name_of(commands, all.at(i)));
  }
  CHECK(listed == QStringList{
                      QStringLiteral("newSession"),
                      QStringLiteral("openSession"),
                      QStringLiteral("openRecent"),
                      QStringLiteral("clearRecent"),
                      QStringLiteral("saveSession"),
                      QStringLiteral("saveSessionAs"),
                      QStringLiteral("addData"),
                      QStringLiteral("compareStations"),
                      QStringLiteral("refresh"),
                      QStringLiteral("exportData"),
                      QStringLiteral("search"),
                      QStringLiteral("settings"),
                      QStringLiteral("showFirstRunCard"),
                      QStringLiteral("keyboardShortcuts"),
                      QStringLiteral("documentation"),
                      QStringLiteral("checkForUpdates"),
                      QStringLiteral("about"),
                      QStringLiteral("quit"),
                  });
  CHECK(static_cast<std::size_t>(listed.size()) == commands.size());
}

// An enabled command with no handler would do nothing: each one here has
// an effect the test sees.
TEST_CASE("Every enabled command does what it says", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  const auto opens = [&harness](const char* popup) {
    return [&harness, popup] {
      CHECK(wait_until_opened(*popup_named(harness, popup)));
    };
  };
  const std::map<QString, std::function<void()>> effects{
      {QStringLiteral("newSession"), opens("unsavedDialog")},
      {QStringLiteral("openSession"),
       [&rig] { CHECK(rig.counter("openSessionRequests") == 1); }},
      {QStringLiteral("saveSession"),
       [&rig] { CHECK(rig.counter("sessionFileRequests") == 1); }},
      {QStringLiteral("saveSessionAs"),
       [&rig] { CHECK(rig.counter("sessionFileRequests") == 1); }},
      {QStringLiteral("search"),
       [&harness] {
         CHECK(item_named(harness, "searchField")->hasActiveFocus());
       }},
      {QStringLiteral("settings"), opens("settingsDialog")},
      {QStringLiteral("showFirstRunCard"),
       [&harness] { CHECK(item_named(harness, "firstRunCard")->isVisible()); }},
      {QStringLiteral("keyboardShortcuts"), opens("shortcutsDialog")},
      {QStringLiteral("documentation"),
       [&rig] { CHECK(rig.counter("linkRequests") == 1); }},
      {QStringLiteral("about"), opens("aboutDialog")},
      {QStringLiteral("addData"),
       [&rig] { CHECK(rig.counter("addFilesRequests") == 1); }},
      {QStringLiteral("checkForUpdates"),
       [&rig] { CHECK(rig.state().releaseCheck()->checking()); }},
      {QStringLiteral("quit"), [&rig] { CHECK(rig.counter("quits") == 1); }},
  };
  QStringList enabled;
  for (const auto& [name, run] : commands_of(actions_of(rig))) {
    if (run->property("enabled").toBool()) {
      enabled.push_back(name);
    }
  }
  QStringList tested;
  for (const auto& [name, unused] : effects) {
    tested.push_back(name);
  }
  REQUIRE(enabled == tested);

  // The card shows on a first run: dismiss it, so that its command shows
  // it again.
  rig.state().firstRun()->dismiss();
  // Something to lose, so that New asks.
  app::add_table(*rig.state().projectLayers(), app::run_table(),
                 QStringLiteral("run.nc"));
  for (const auto& [name, effect] : effects) {
    DYNAMIC_SECTION("" << name.toStdString()) {
      trigger(*command(rig, name.toLatin1().constData()));
      effect();
    }
  }
}

TEST_CASE("Documentation asks Main.qml to open the documentation's page",
          "[ui][shell]") {
  const ScratchDir dir;
  const ShellRig rig{dir.path()};
  trigger(*command(rig, "documentation"));
  CHECK(rig.counter("linkRequests") == 1);
  CHECK(rig.shell().property("lastLink").toUrl() ==
        rig.shell().property("documentationUrl").toUrl());
}

TEST_CASE("The shell opens only the project's pages", "[ui][shell]") {
  const ScratchDir dir;
  const ShellRig rig{dir.path()};
  const auto open = [&rig](const char* link) {
    bool went = false;
    REQUIRE(QMetaObject::invokeMethod(
        &rig.shell(), "openLink", Q_RETURN_ARG(bool, went),
        Q_ARG(QUrl, QUrl{QString::fromUtf8(link)})));
    return went;
  };
  CHECK(open("https://github.com/zcobell/MetOceanViewer"));
  CHECK(open("https://github.com/zcobell/MetOceanViewer/releases/tag/v5.1.0"));
  CHECK(rig.counter("linkRequests") == 2);
  CHECK_FALSE(open("http://github.com/zcobell/MetOceanViewer"));
  CHECK_FALSE(open("https://github.com/zcobell/MetOceanViewerX"));
  CHECK_FALSE(open("https://example.com/"));
  CHECK_FALSE(open("file:///etc/passwd"));
  CHECK(rig.counter("linkRequests") == 2);
}

TEST_CASE("A built command's keys run it", "[ui][shell]") {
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

  SECTION("Ctrl , opens Settings; Escape closes it and the focus goes back") {
    harness.press_key(Qt::Key_K, Qt::ControlModifier);
    harness.press_key(Qt::Key_Comma, Qt::ControlModifier);
    REQUIRE(wait_until_opened(*settings));
    harness.press_key(Qt::Key_Escape);
    REQUIRE(wait_until_closed(*settings));
    CHECK(item_named(harness, "searchField")->hasActiveFocus());
  }

  SECTION("Ctrl Q asks to quit") {
    harness.press_key(Qt::Key_Q, Qt::ControlModifier);
    CHECK(rig.counter("quits") == 1);
  }

  SECTION("the session's keys") {
    harness.press_key(Qt::Key_O, Qt::ControlModifier);
    CHECK(rig.counter("openSessionRequests") == 1);
    harness.press_key(Qt::Key_S, Qt::ControlModifier);
    CHECK(rig.counter("sessionFileRequests") == 1);
    harness.press_key(Qt::Key_S, Qt::ControlModifier | Qt::ShiftModifier);
    CHECK(rig.counter("sessionFileRequests") == 2);
    app::add_table(*rig.state().projectLayers(), app::run_table(),
                   QStringLiteral("run.nc"));
    harness.press_key(Qt::Key_N, Qt::ControlModifier);
    CHECK(wait_until_opened(*popup_named(harness, "unsavedDialog")));
  }

  SECTION("the keys are inert while a dialog holds the focus") {
    harness.press_key(Qt::Key_Comma, Qt::ControlModifier);
    REQUIRE(wait_until_opened(*settings));
    harness.press_key(Qt::Key_K, Qt::ControlModifier);
    harness.press_key(Qt::Key_Q, Qt::ControlModifier);
    CHECK(rig.counter("searchTriggers") == 0);
    CHECK(rig.counter("quits") == 0);
    CHECK(settings->property("visible").toBool());
  }
}

// Decision 102: on macOS the native menu bar's items own the keys; without
// it, the commands' Shortcuts do. Either way a key runs its command once.
TEST_CASE("Each key runs its command once, with or without the menu bar",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QObject& actions = actions_of(rig);
  const QObject* const search = command(rig, "search");

  SECTION("the commands' Shortcuts") {
    CHECK(search->property("shortcut").toString().isEmpty());
  }

  SECTION("the menu bar's items, as on macOS") {
    REQUIRE(actions.setProperty("keysInMenuBar", true));
    REQUIRE(rig.shell().setProperty("withMenuBar", true));
    REQUIRE(rig.harness.find(QStringLiteral("macMenuBar")) != nullptr);
    // The items have the keys, which are their Actions' shortcuts.
    CHECK_FALSE(search->property("keyShortcut")
                    .value<QObject*>()
                    ->property("enabled")
                    .toBool());
  }

  rig.harness.press_key(Qt::Key_K, Qt::ControlModifier);
  CHECK(rig.counter("searchTriggers") == 1);
  CHECK(item_named(rig.harness, "searchField")->hasActiveFocus());
}

TEST_CASE("The brand menu holds the commands and runs them", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  const QQuickItem* const button = item_named(harness, "menuButton");
  QObject* const menu = popup_named(harness, "brandMenu");
  open_from_keyboard(harness, *button, *menu);
  check_drawn_in_window(harness, *menu);
  check_popup_gap(harness, *button, *menu);
  CHECK(harness.accessibility_tree().contains(
      QStringLiteral("  PopupMenu \"\" focused\n"
                     "    MenuItem \"New session\"\n"
                     "    MenuItem \"Open session…\"\n"
                     "    MenuItem \"Open recent\" disabled\n"
                     "    MenuItem \"Save session\"\n"
                     "    MenuItem \"Save session as…\"\n"
                     "    Separator \"\"\n"
                     "    MenuItem \"Add data…\"\n"
                     "    MenuItem \"Compare stations\" disabled\n"
                     "    MenuItem \"Refresh\" disabled\n"
                     "    MenuItem \"Export…\" disabled\n"
                     "    Separator \"\"\n"
                     "    MenuItem \"Settings\"\n"
                     "    Separator \"\"\n"
                     "    MenuItem \"Show welcome card\"\n"
                     "    MenuItem \"Keyboard shortcuts\"\n"
                     "    MenuItem \"Documentation\"\n"
                     "    MenuItem \"Check for updates\"\n"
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
    // New, Open, Save, Save as, Add data, Settings: Down skips the disabled.
    for (int row = 0; row < 6; ++row) {
      harness.press_key(Qt::Key_Down);
    }
    harness.press_key(Qt::Key_Return);
    QObject* const settings = popup_named(harness, "settingsDialog");
    REQUIRE(wait_until_opened(*settings));
    CHECK_FALSE(menu->property("visible").toBool());
    harness.press_key(Qt::Key_Escape);
    REQUIRE(wait_until_closed(*settings));
    CHECK(button->hasActiveFocus());
  }

  SECTION("Quit asks to quit") {
    // The session's four, Add data, Settings, the three Help rows, Check for
    // updates, About, Quit: Down skips the disabled rows.
    for (int row = 0; row < 12; ++row) {
      harness.press_key(Qt::Key_Down);
    }
    harness.press_key(Qt::Key_Return);
    CHECK(rig.counter("quits") == 1);
  }
}

// MacMenuBar is made only on macOS (Main.qml); here it is loaded on every
// OS, so a command added to one menu and not the other fails somewhere.
TEST_CASE("The macOS menu bar holds the brand menu's commands", "[ui][shell]") {
  const ScratchDir dir;
  const ShellRig rig{dir.path()};
  const std::map<QString, QObject*> commands = commands_of(actions_of(rig));
  REQUIRE(rig.shell().setProperty("withMenuBar", true));
  QQuickItem* const bar = item_named(rig.harness, "macMenuBar");
  QStringList in_bar;
  const QQmlListReference menus{bar, "menus"};
  REQUIRE(menus.isValid());
  for (qsizetype i = 0; i < menus.count(); ++i) {
    in_bar += menu_commands(*menus.at(i), commands);
  }
  QStringList in_brand_menu =
      menu_commands(*popup_named(rig.harness, "brandMenu"), commands);
  in_bar.sort();
  in_brand_menu.sort();
  CHECK(in_bar == in_brand_menu);
  // Every command but Search, which is the search field's, and the two of Open
  // recent, a menu in either (test_session_menu.cpp).
  CHECK(static_cast<std::size_t>(in_bar.size()) == commands.size() - 3);
  CHECK_FALSE(in_bar.contains(QStringLiteral("search")));
}

// Its native entries can be reached while a dialog is open, which the commands'
// keys cannot.
TEST_CASE("The macOS menu bar's entries wait for an open dialog, but for Quit",
          "[ui][shell]") {
  const ScratchDir dir;
  const ShellRig rig{dir.path()};
  const QuickHarness& harness = rig.harness;
  REQUIRE(rig.shell().setProperty("withMenuBar", true));
  // Each of its menus' entries, by what it says.
  std::map<QString, const QQuickItem*> entries;
  const QQmlListReference menus{item_named(harness, "macMenuBar"), "menus"};
  for (qsizetype i = 0; i < menus.count(); ++i) {
    const int count = menus.at(i)->property("count").toInt();
    for (int row = 0; row < count; ++row) {
      QQuickItem* entry = nullptr;
      REQUIRE(QMetaObject::invokeMethod(menus.at(i), "itemAt",
                                        Q_RETURN_ARG(QQuickItem*, entry),
                                        Q_ARG(int, row)));
      entries.emplace(entry->property("text").toString(), entry);
    }
  }
  const auto enabled = [&entries](const QString& text) {
    return entries.at(text)->isEnabled();
  };
  const QString settings = QStringLiteral("Settings");
  const QString export_data = QStringLiteral("Export…");
  const QString quit = QStringLiteral("Quit");
  CHECK(enabled(settings));
  CHECK_FALSE(enabled(export_data));  // no chart

  for (const char* const name :
       {"expandedChart", "addDataDialog", "exportDialog", "quitDialog",
        "aboutDialog", "settingsDialog", "releaseNotesDialog",
        "shortcutsDialog"}) {
    INFO(name);
    QObject* const dialog = popup_named(harness, name);
    REQUIRE(QMetaObject::invokeMethod(dialog, "open"));
    REQUIRE(wait_until_opened(*dialog));
    CHECK_FALSE(enabled(settings));
    CHECK(enabled(quit));
    REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
    REQUIRE(wait_until_closed(*dialog));
    CHECK(enabled(settings));
    CHECK_FALSE(enabled(export_data));
  }
}

// Nobody lists the dialogs: each says itself that it is open (OpenDialogs).
TEST_CASE("A dialog the Shell does not know holds the keys and the menu bar",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  REQUIRE(rig.shell().setProperty("withMenuBar", true));
  QObject* const stranger = popup_named(harness, "strangerDialog");
  // Whether Search's keys and Settings' entry in the menu bar do something.
  const auto keys_run = [&] {
    const int before = rig.counter("searchTriggers");
    harness.press_key(Qt::Key_K, Qt::ControlModifier);
    return rig.counter("searchTriggers") > before;
  };
  const auto entry_enabled = [&rig] {
    return command(rig, "settings")
        ->property("menuBarAction")
        .value<QObject*>()
        ->property("enabled")
        .toBool();
  };
  REQUIRE(keys_run());
  REQUIRE(entry_enabled());

  // The second time too: each opening and closing is told.
  for (int time = 0; time < 2; ++time) {
    INFO("time " << time);
    REQUIRE(QMetaObject::invokeMethod(stranger, "open"));
    REQUIRE(wait_until_opened(*stranger));
    CHECK_FALSE(keys_run());
    CHECK_FALSE(entry_enabled());
    REQUIRE(QMetaObject::invokeMethod(stranger, "close"));
    REQUIRE(wait_until_closed(*stranger));
    CHECK(keys_run());
    CHECK(entry_enabled());
  }

  // One that goes while it is open leaves nothing behind.
  REQUIRE(QMetaObject::invokeMethod(stranger, "open"));
  REQUIRE(wait_until_opened(*stranger));
  delete stranger;
  CHECK(entry_enabled());
}

TEST_CASE("A second click on the menu and help buttons closes their menus",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  check_clicks_toggle(rig.harness, *item_named(rig.harness, "menuButton"),
                      *popup_named(rig.harness, "brandMenu"));
  // A click on another button closes the one and opens the other.
  check_clicks_toggle(rig.harness, *item_named(rig.harness, "helpButton"),
                      *popup_named(rig.harness, "helpMenu"));
  CHECK_FALSE(is_open(*popup_named(rig.harness, "brandMenu")));
}

TEST_CASE("The search's sources open just under their chip", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  harness.click(*item_named(harness, "searchField"));
  const QQuickItem* const chip = item_named(harness, "scopeChip");
  REQUIRE(drive_until([&] { return chip->isVisible() and chip->width() > 0; },
                      std::chrono::seconds{5}));
  harness.click(*chip);
  const QObject* const menu = popup_named(harness, "scopeMenu");
  REQUIRE(wait_until_opened(*menu));
  check_popup_gap(harness, *chip, *menu);
}

TEST_CASE("The help button's menu holds Help's three commands", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  QObject* const menu = popup_named(harness, "helpMenu");
  open_from_keyboard(harness, *item_named(harness, "helpButton"), *menu);
  check_drawn_in_window(harness, *menu);
  check_popup_gap(harness, *item_named(harness, "helpButton"), *menu);
  CHECK(menu_commands(*menu, commands_of(actions_of(rig))) ==
        QStringList{QStringLiteral("showFirstRunCard"),
                    QStringLiteral("keyboardShortcuts"),
                    QStringLiteral("documentation")});

  SECTION(
      "Keyboard shortcuts lists every enabled command with keys, then "
      "the keys of the map, the chart, a compared station, the table and "
      "the scatter plot") {
    harness.press_key(Qt::Key_Down);
    harness.press_key(Qt::Key_Down);
    harness.press_key(Qt::Key_Return);
    REQUIRE(wait_until_opened(*popup_named(harness, "shortcutsDialog")));
    const auto keys_of = [&rig](const char* name) {
      return command(rig, name)->property("keysText").toString();
    };
#ifdef Q_OS_MACOS
    const auto details_keys = QStringLiteral("⌘ Enter");
#else
    const auto details_keys = QStringLiteral("Ctrl+Enter");
#endif
    INFO(shortcut_list(harness).join(u'|').toStdString());
    CHECK(shortcut_list(harness) ==
          QStringList{QStringLiteral("New session"),
                      keys_of("newSession"),
                      QStringLiteral("Open session…"),
                      keys_of("openSession"),
                      QStringLiteral("Save session"),
                      keys_of("saveSession"),
                      QStringLiteral("Save session as…"),
                      keys_of("saveSessionAs"),
                      QStringLiteral("Add data…"),
                      keys_of("addData"),
                      QStringLiteral("Search stations"),
                      keys_of("search"),
                      QStringLiteral("Settings"),
                      keys_of("settings"),
                      QStringLiteral("Quit"),
                      keys_of("quit"),
                      QStringLiteral("On the map"),
                      QStringLiteral("Pan the map"),
                      QStringLiteral("Arrow keys"),
                      QStringLiteral("Zoom in or out"),
                      QStringLiteral("+ -"),
                      QStringLiteral("Reset the view"),
                      QStringLiteral("Home"),
                      QStringLiteral("On the chart"),
                      QStringLiteral("Move the crosshair"),
                      QStringLiteral("← →"),
                      QStringLiteral("Move it by a time step"),
                      QStringLiteral("Shift+← →"),
                      QStringLiteral("Remove it"),
                      QStringLiteral("Esc"),
                      QStringLiteral("Zoom in or out"),
                      QStringLiteral("+ -"),
                      QStringLiteral("Show the whole range"),
                      QStringLiteral("0"),
                      QStringLiteral("Pan by half the window"),
                      QStringLiteral("Page Up, Page Down"),
                      QStringLiteral("Go to the start or end"),
                      QStringLiteral("Home, End"),
                      QStringLiteral("Expand the chart"),
                      QStringLiteral("Enter"),
                      QStringLiteral("Scroll the expanded chart"),
                      QStringLiteral("↑ ↓"),
                      QStringLiteral("In the table of all stations"),
                      QStringLiteral("Go to another station"),
                      QStringLiteral("↑ ↓, Page Up, Page Down"),
                      QStringLiteral("Select it"),
                      QStringLiteral("Space"),
                      QStringLiteral("Show it, and close the table"),
                      QStringLiteral("Enter"),
                      QStringLiteral("Sort, on the headings"),
                      QStringLiteral("← →, Enter"),
                      QStringLiteral("On a compared station"),
                      QStringLiteral("Show or hide its line"),
                      QStringLiteral("Space"),
                      QStringLiteral("Highlight it"),
                      QStringLiteral("Enter"),
                      QStringLiteral("Open its details"),
                      details_keys,
                      QStringLiteral("Remove it"),
                      QStringLiteral("Delete, Backspace"),
                      QStringLiteral("On the chart's table"),
                      QStringLiteral("Go to another row"),
                      QStringLiteral("↑ ↓, Page Up, Page Down"),
                      QStringLiteral("Go to the first or last row"),
                      QStringLiteral("Home, End"),
                      QStringLiteral("Scroll the columns"),
                      QStringLiteral("← →"),
                      QStringLiteral("Zoom as on the chart"),
                      QStringLiteral("+ - 0"),
                      QStringLiteral("On a scatter plot"),
                      QStringLiteral("Go from mark to mark"),
                      QStringLiteral("Arrow keys"),
                      QStringLiteral("Go to the lowest or highest"),
                      QStringLiteral("Home, End"),
                      QStringLiteral("Show the mark's card"),
                      QStringLiteral("Enter")});
    // It fits the smallest window (decision 100).
    const QObject& dialog = *popup_named(harness, "shortcutsDialog");
    CHECK(dialog.property("implicitWidth").toDouble() <= 960 - 32);
    CHECK(dialog.property("implicitHeight").toDouble() <= 600 - 32);
  }
}

TEST_CASE("Settings opens at the section asked for, and forgets it",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  QObject* const settings = popup_named(harness, "settingsDialog");
  harness.click(*item_named(harness, "updateSettingsButton"));
  REQUIRE(wait_until_opened(*settings));
  CHECK(settings->property("section").toString() == QStringLiteral("updates"));
  harness.press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(*settings));
  CHECK(settings->property("section").toString().isEmpty());

  harness.press_key(Qt::Key_Comma, Qt::ControlModifier);
  REQUIRE(wait_until_opened(*settings));
  CHECK(settings->property("section").toString().isEmpty());
}
