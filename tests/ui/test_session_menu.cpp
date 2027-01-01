// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The session in the shell: Open recent in the brand menu and in the macOS menu
// bar, the question before unsaved work is lost (UnsavedDialog.qml) and the one
// before a save replaces another program's file (ReplaceFileDialog.qml). What
// the commands do is tests/app/test_session_commands.cpp's.

#include <QMetaObject>
#include <QObject>
#include <QQmlListReference>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

#include "../app/export_test_support.hpp"
#include "../app/project_layer_fixtures.hpp"
#include "control_checklist.hpp"
#include "mov/app/add_data.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/quit_guard.hpp"
#include "mov/app/recent_sessions.hpp"
#include "mov/app/session_commands.hpp"
#include "mov/app/sessions.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/add_data.hpp"
#include "shell_rig.hpp"

using namespace mov::test;

namespace {

using mov::app::SessionCommands;
using mov::app::Sessions;
using namespace std::chrono_literals;

/// The Shell over a session.
struct SessionShell {
  explicit SessionShell(ShellWindow size = ShellWindow::usual)
      : shell{dir.path(), size} {}

  [[nodiscard]] QuickHarness& harness() { return shell.harness; }
  [[nodiscard]] mov::app::AppState& state() { return shell.state(); }
  [[nodiscard]] SessionCommands& commands() {
    return *state().sessionCommands();
  }
  [[nodiscard]] QObject& popup(const char* name) {
    return *popup_named(harness(), name);
  }
  [[nodiscard]] int layers() { return state().projectLayers()->count(); }

  /// Something to lose.
  void add_layer() {
    app::add_table(*state().projectLayers(), app::run_table(),
                   QStringLiteral("run.nc"));
  }
  [[nodiscard]] bool settle() {
    return drive_until(
        [this] {
          return not state().sessions().saving() and
                 not state().sessions().opening();
        },
        30s);
  }
  /// A session of the layers there are, in a file.
  std::filesystem::path save(const char* name) {
    const auto path = dir / name;
    REQUIRE(state().sessions().save_as(path) == Sessions::SaveStart::started);
    REQUIRE(settle());
    return path;
  }
  void open_recent(int row) {
    commands().openRecent(state().recentSessions()->rows()[row]);
  }
  /// A file that is being added, for as long as its options are not chosen.
  void add_file() {
    mov::app::AddData& add = *state().addData();
    const auto before = add.files()->files().size();
    add.addFiles({app::url_of(fixture("io/hwm/hwm_header.csv"))});
    REQUIRE(drive_until(
        [&] {
          const auto& files = add.files()->files();
          return files.size() == before + 1 and
                 files.back().status == mov::view::AddStatus::needs_options;
        },
        30s));
  }
  void press(QObject& dialog, const char* button) {
    harness().click(*item_in(*part(dialog, "contentItem"), button));
  }

  ScratchDir dir;
  ShellRig shell;
};

[[nodiscard]] QQuickItem* row_at(QObject& menu, int at) {
  QQuickItem* item = nullptr;
  REQUIRE(QMetaObject::invokeMethod(
      &menu, "itemAt", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, at)));
  REQUIRE(item != nullptr);
  return item;
}

/// The texts of `menu`'s rows from the top, empty for a separator.
[[nodiscard]] QStringList row_texts(QObject& menu) {
  QStringList texts;
  const int count = menu.property("count").toInt();
  for (int at = 0; at < count; ++at) {
    texts << row_at(menu, at)->property("text").toString();
  }
  return texts;
}

/// Goes down the open menu to its row `name`, at most as far as it has rows.
void go_down_to(QuickHarness& harness, const QString& name) {
  for (int row = 0; row < 20; ++row) {
    harness.press_key(Qt::Key_Down);
    if (focused_name(harness) == name) {
      return;
    }
  }
  FAIL("no row " << name.toStdString());
}

}  // namespace

// ---- Open recent ------------------------------------------------------------

TEST_CASE("Open recent lists the last sessions and opens one",
          "[ui][session]") {
  SessionShell rig;
  QuickHarness& harness = rig.harness();
  rig.add_layer();
  rig.save("one.movs");
  rig.add_layer();
  rig.save("two.movs");
  REQUIRE(rig.state().sessions().start_new());
  open_from_keyboard(harness, *item_named(harness, "menuButton"),
                     rig.popup("brandMenu"));
  go_down_to(harness, QStringLiteral("Open recent"));
  harness.press_key(Qt::Key_Right);
  QObject& recent = rig.popup("recentMenu");
  REQUIRE(wait_until_opened(recent));
  // The list makes its rows as it is laid out.
  REQUIRE(drive_until(
      [&harness] {
        return harness.accessibility_tree().contains(
            QStringLiteral("\"Clear this list\""));
      },
      5s));
  CHECK(row_texts(recent) == QStringList{QStringLiteral("two.movs"),
                                         QStringLiteral("one.movs"), QString{},
                                         QStringLiteral("Clear this list")});
  check_drawn_in_window(harness, recent);

  SECTION("a row opens its session") {
    go_down_to(harness, QStringLiteral("one.movs"));
    harness.press_key(Qt::Key_Return);
    REQUIRE(drive_until([&rig] { return rig.layers() == 1; }, 30s));
    REQUIRE(rig.settle());
    CHECK(rig.commands().title() == "one.movs");
    CHECK_FALSE(rig.popup("brandMenu").property("visible").toBool());
  }
  SECTION("the last row forgets them") {
    go_down_to(harness, QStringLiteral("Clear this list"));
    harness.press_key(Qt::Key_Return);
    CHECK(rig.state().recentSessions()->rows().isEmpty());
    CHECK_FALSE(recent.property("enabled").toBool());
  }
}

TEST_CASE("The macOS menu bar has the recent sessions too", "[ui][session]") {
  SessionShell rig;
  rig.add_layer();
  rig.save("one.movs");
  rig.add_layer();
  rig.save("two.movs");
  REQUIRE(rig.state().sessions().start_new());
  REQUIRE(rig.shell.shell().setProperty("withMenuBar", true));
  const QQmlListReference menus{item_named(rig.harness(), "macMenuBar"),
                                "menus"};
  REQUIRE(menus.count() > 0);
  auto* const recent =
      menus.at(0)->findChild<QObject*>(QStringLiteral("macRecentMenu"));
  REQUIRE(recent != nullptr);
  CHECK(recent->property("enabled").toBool());
  const auto row = [recent](int at) { return row_at(*recent, at); };
  const QStringList rows = row_texts(*recent);
  REQUIRE(rows.size() == 4);
  CHECK(rows[0].startsWith("two.movs – "));
  CHECK(rows[1].startsWith("one.movs – "));
  CHECK(rows[3] == "Clear this list");

  SECTION("a row opens its session") {
    REQUIRE(QMetaObject::invokeMethod(row(1), "triggered"));
    REQUIRE(drive_until([&rig] { return rig.layers() == 1; }, 30s));
    REQUIRE(rig.settle());
  }
  SECTION("none can be opened over a dialog") {
    QObject& about = rig.popup("aboutDialog");
    REQUIRE(QMetaObject::invokeMethod(&about, "open"));
    REQUIRE(wait_until_opened(about));
    CHECK_FALSE(recent->property("enabled").toBool());
  }
  SECTION("the last row forgets them") {
    REQUIRE(QMetaObject::invokeMethod(
        row(3)->property("action").value<QObject*>(), "trigger"));
    CHECK(rig.state().recentSessions()->rows().isEmpty());
    CHECK_FALSE(recent->property("enabled").toBool());
  }
}

// ---- The question before unsaved work is lost -------------------------------

TEST_CASE("The question about a session without a file", "[ui][session]") {
  SessionShell rig;
  rig.add_layer();
  rig.commands().startNew();
  QObject& question = rig.popup("unsavedDialog");
  REQUIRE(wait_until_opened(question));
  const std::string tree = rig.harness().accessibility_tree().toStdString();
  INFO(tree);
  CHECK(tree.contains(
      "  Dialog \"Save this session?\" focused\n"
      "    Button \"Close\"\n"
      "    StaticText \"This session has not been saved to a file yet.\"\n"
      "    StaticText \"Changes you don't save are lost when the new session "
      "starts.\"\n"
      "    Button \"Don't save\"\n"
      "    Button \"Cancel\"\n"
      "    Button \"Save…\" focused\n"));
  CHECK(tab_through(rig.harness(), 4) ==
        QStringList{QStringLiteral("Close"), QStringLiteral("Don't save"),
                    QStringLiteral("Cancel"), QStringLiteral("Save…")});
  check_drawn_in_window(rig.harness(), question);

  SECTION("Enter saves: it asks where") {
    rig.harness().press_key(Qt::Key_Return);
    CHECK(rig.shell.counter("sessionFileRequests") == 1);
    CHECK(wait_until_closed(question));
    CHECK(rig.layers() == 1);
    rig.commands().saveTo(app::url_of(rig.dir / "a.movs"));
    REQUIRE(rig.settle());
    CHECK(rig.layers() == 0);
  }
  SECTION("Don't save") {
    rig.press(question, "discardButton");
    CHECK(wait_until_closed(question));
    CHECK(rig.layers() == 0);
    CHECK(rig.shell.counter("sessionFileRequests") == 0);
  }
  SECTION("and the ways to stay") {
    SECTION("Cancel") { rig.press(question, "cancelUnsavedButton"); }
    SECTION("Close") { rig.press(question, "closeButton"); }
    SECTION("Escape") {
      rig.harness().press_key(Qt::Key_Escape);
      CHECK(wait_until_closed(question));
    }
    CHECK(wait_until_closed(question));
    CHECK_FALSE(rig.commands().asking());
    CHECK(rig.layers() == 1);
  }
}

TEST_CASE("The question names the files, and what waits for it",
          "[ui][session]") {
  SessionShell rig;
  rig.add_layer();
  rig.save("other.movs");
  rig.save("ivan.movs");
  rig.add_layer();
  QObject& question = rig.popup("unsavedDialog");
  const auto tree = [&rig] {
    const std::string text = rig.harness().accessibility_tree().toStdString();
    UNSCOPED_INFO(text);
    return text;
  };

  SECTION("an open") {
    rig.open_recent(1);
    REQUIRE(wait_until_opened(question));
    const std::string shown = tree();
    CHECK(shown.contains("Dialog \"Save the changes?\""));
    CHECK(shown.contains("\"ivan.movs has changes that are not saved.\""));
    CHECK(shown.contains(
        "\"Changes you don't save are lost when other.movs opens.\""));
    // It has a file: no dots.
    CHECK(shown.contains("Button \"Save\" focused"));
    rig.harness().press_key(Qt::Key_Return);
    REQUIRE(drive_until([&rig] { return rig.layers() == 1; }, 30s));
    REQUIRE(rig.settle());
    CHECK(rig.commands().title() == "other.movs");
    REQUIRE(wait_until_closed(question));
  }
  SECTION("a quit") {
    CHECK_FALSE(rig.state().quitGuard()->requestQuit());
    REQUIRE(wait_until_opened(question));
    const std::string shown = tree();
    CHECK(shown.contains("Changes you don't save are lost when "));
    CHECK(shown.contains(" quits.\""));
    // No export is under way.
    CHECK_FALSE(shown.contains("export"));
    CHECK(rig.shell.counter("quits") == 0);
    rig.press(question, "discardButton");
    CHECK(rig.shell.counter("quits") == 1);
    CHECK(rig.state().quitGuard()->requestQuit());
  }
}

TEST_CASE("The question about files that are still being added",
          "[ui][session]") {
  SessionShell rig;
  rig.add_file();
  QObject& question = rig.popup("unsavedDialog");

  SECTION("alone, it has nothing to save") {
    rig.commands().startNew();
    REQUIRE(wait_until_opened(question));
    const std::string tree = rig.harness().accessibility_tree().toStdString();
    INFO(tree);
    CHECK(tree.contains(
        "  Dialog \"Start a new session now?\" focused\n"
        "    Button \"Close\"\n"
        "    StaticText \"A file is still being added to this session. It "
        "will be left out.\"\n"
        "    Button \"Start new session\"\n"
        "    Button \"Cancel\" focused\n"));
    rig.press(question, "discardButton");
    CHECK(wait_until_closed(question));
    CHECK(rig.state().addData()->files()->files()[0].status ==
          mov::view::AddStatus::cancelled);
  }
  SECTION("at an open") {
    rig.add_file();
    rig.commands().open(rig.dir / "other.movs");
    REQUIRE(wait_until_opened(question));
    const std::string tree = rig.harness().accessibility_tree().toStdString();
    INFO(tree);
    CHECK(tree.contains(
        "  Dialog \"Open another session now?\" focused\n"
        "    Button \"Close\"\n"
        "    StaticText \"other.movs takes the place of this session.\"\n"
        "    StaticText \"2 files are still being added to this session. They "
        "will be left out.\"\n"
        "    Button \"Open anyway\"\n"
        "    Button \"Cancel\" focused\n"));
  }
  SECTION("at a quit") {
    const bool two = GENERATE(true, false);
    CAPTURE(two);
    if (two) {
      rig.add_file();
    }
    CHECK_FALSE(rig.state().quitGuard()->requestQuit());
    REQUIRE(wait_until_opened(question));
    const std::string tree = rig.harness().accessibility_tree().toStdString();
    INFO(tree);
    CHECK(tree.contains("  Dialog \"Quit now?\" focused\n"));
    CHECK(tree.contains(
        two ? "\"2 files are still being added to this session. They will not "
              "be added.\""
            : "\"A file is still being added to this session. It will not be "
              "added.\""));
    CHECK(tree.contains("Button \"Quit anyway\""));
  }
  SECTION("beside changes") {
    rig.add_layer();
    rig.commands().startNew();
    REQUIRE(wait_until_opened(question));
    const std::string tree = rig.harness().accessibility_tree().toStdString();
    INFO(tree);
    CHECK(tree.contains("Dialog \"Save this session?\""));
    CHECK(tree.contains("\"A file is still being added to this session."));
    CHECK(tree.contains("Button \"Save…\" focused"));
  }
}

// A name may have as many bytes as a file's name can.
TEST_CASE("The question about a long file name fits the smallest window",
          "[ui][session]") {
  SessionShell rig{ShellWindow::narrowest};
  rig.save((std::string(200, 'w') + ".movs").c_str());
  REQUIRE(rig.state().sessions().start_new());
  const bool changes = GENERATE(true, false);
  CAPTURE(changes);
  if (changes) {
    rig.add_layer();
  } else {
    rig.add_file();
  }
  rig.open_recent(0);
  const QObject& question = rig.popup("unsavedDialog");
  REQUIRE(wait_until_opened(question));
  const QQuickItem& body = *part(question, "contentItem");
  const QRectF box =
      body.mapRectToScene(QRectF{0, 0, body.width(), body.height()});
  CHECK(QRectF{rig.harness().window().contentItem()->boundingRect()}.contains(
      box));
  CHECK(box.width() < 500);
}

// What was done since the question opened is asked about at once, while the
// dialog still goes.
TEST_CASE("The question opens again when there is more to lose",
          "[ui][session]") {
  SessionShell rig;
  QObject& question = rig.popup("unsavedDialog");
  rig.add_layer();
  rig.commands().startNew();
  REQUIRE(wait_until_opened(question));
  rig.add_layer();
  rig.press(question, "discardButton");
  REQUIRE(rig.commands().asking());
  CHECK(wait_until_opened(question));
  CHECK(rig.layers() == 2);
  rig.press(question, "discardButton");
  CHECK(wait_until_closed(question));
  CHECK(rig.layers() == 0);
}

// It has no window to open in.
TEST_CASE("A save dialog that does not open ends what waits for it",
          "[ui][session]") {
  SessionShell rig;
  rig.add_layer();
  rig.commands().startNew();
  rig.commands().saveFirst();
  REQUIRE(rig.shell.counter("sessionFileRequests") == 1);
  QuickHarness other;
  static_cast<void>(require_loaded(other.load_source(
      R"(
import QtQuick
import MetOceanViewer
Item {
    id: root
    required property AppState appState
    Component {
        id: dialog
        SessionFileDialog {
            session: root.appState.sessionCommands
        }
    }
    function choose() {
        dialog.createObject(null).choose("file:///a.movs");
    }
}
)",
      {{QStringLiteral("appState"),
        QVariant::fromValue(static_cast<QObject*>(&rig.state()))}})));
  REQUIRE(QMetaObject::invokeMethod(&other.root(), "choose"));
  // New is over: this is a save and no more.
  rig.save("a.movs");
  CHECK(rig.layers() == 1);
}

// ---- Another program's file -------------------------------------------------

TEST_CASE("The question before another program's file is replaced",
          "[ui][session]") {
  SessionShell rig;
  rig.add_layer();
  const auto path = rig.save("ivan.movs");
  rig.add_layer();
  std::ofstream{path} << "not ours";
  rig.harness().press_key(Qt::Key_S, Qt::ControlModifier);
  QObject& question = rig.popup("replaceFileDialog");
  REQUIRE(wait_until_opened(question));
  const std::string tree = rig.harness().accessibility_tree().toStdString();
  INFO(tree);
  CHECK(tree.contains(
      "  Dialog \"Replace the file?\" focused\n"
      "    Button \"Close\"\n"
      "    StaticText \"Another program has changed ivan.movs since you "
      "opened or saved it. Replacing it loses what that program wrote.\"\n"
      "    Button \"Replace\"\n"
      "    Button \"Cancel\" focused\n"));
  const auto size = [&path] { return std::filesystem::file_size(path); };

  SECTION("Enter and Escape leave it") {
    rig.harness().press_key(GENERATE(Qt::Key_Return, Qt::Key_Escape));
    CHECK(wait_until_closed(question));
    REQUIRE(rig.settle());
    CHECK(size() == 8);
    CHECK(rig.state().sessions().changed());
  }
  SECTION("Replace") {
    rig.press(question, "replaceFileButton");
    CHECK(wait_until_closed(question));
    REQUIRE(rig.settle());
    CHECK(size() > 8);
    CHECK_FALSE(rig.state().sessions().changed());
  }
}
