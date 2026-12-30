// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The Shell (src/ui/qml/Shell.qml) on the composition's AppState in a
// scratch directory, without the map, and the helpers its tests share
// (test_shell.cpp, test_shell_commands.cpp).

#include <QAccessible>
#include <QAccessibleInterface>
#include <QByteArray>
#include <QMetaObject>
#include <QMetaProperty>
#include <QObject>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <utility>

#include "control_checklist.hpp"
#include "mov/app/app_services.hpp"
#include "mov/app/app_state.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/ui/application.hpp"
#include "mov/view/country.hpp"

namespace mov::test {

/// The Shell as Main.qml places it, with counters for what it asks of
/// Main.qml (`quits`, `linkRequests`, `addFilesRequests`,
/// `stationFileRequests`, `saveFileRequests`), for the triggers of the commands
/// not built yet (`disabledTriggers`) and of Search (`searchTriggers`);
/// `fallback` stands in for the map. `withMenuBar` adds the macOS menu bar, as
/// Main.qml does on macOS. `asideMoves` counts how often the map's controls
/// went beside Details or back. The map keeps `mapBottomInset` at the bottom
/// for its attribution. `narrowest` makes the window the narrowest the app
/// allows. The export's save dialog, wired as in Main.qml, opens only
/// `withSaveDialog`. `strangerDialog` is one that the Shell does not have.
inline const QByteArray shell_in_window = R"(
import QtQuick
import MetOceanViewer
import MetOceanViewer.Design
Shell {
    id: shell
    property int quits: 0
    property int addFilesRequests: 0
    property int stationFileRequests: 0
    property int linkRequests: 0
    property url lastLink
    property int disabledTriggers: 0
    property int searchTriggers: 0
    property int asideMoves: 0
    property int saveFileRequests: 0
    property url lastSaveFile
    property string lastSaveFilter
    property bool withSaveDialog: false
    property bool withMenuBar: false
    property bool narrowest: false
    width: shell.narrowest ? Tokens.windowMinimumWidth : 1280
    height: shell.narrowest ? Tokens.windowMinimumHeight : 800
    mapBottomInset: 28
    focusFallback: fallback
    onQuitRequested: shell.quits += 1
    onAddFilesRequested: shell.addFilesRequests += 1
    onStationFileRequested: shell.stationFileRequests += 1
    onLinkRequested: link => {
        shell.linkRequests += 1;
        shell.lastLink = link;
    }
    choosingExportFile: saveDialog.visible
    onSaveFileRequested: (file, nameFilter) => {
        shell.saveFileRequests += 1;
        shell.lastSaveFile = file;
        shell.lastSaveFilter = nameFilter;
        if (shell.withSaveDialog)
            saveDialog.choose(file, nameFilter);
    }
    ExportFileDialog {
        id: saveDialog
        objectName: "exportFileDialog"
        exporter: shell.appState.exporter
    }
    Component.onCompleted: {
        for (const name of ["newSession", "openSession", "saveSession", "saveSessionAs"])
            shell.actions[name].triggered.connect(() => shell.disabledTriggers += 1);
        shell.actions.search.triggered.connect(() => shell.searchTriggers += 1);
    }
    Connections {
        target: shell.mapLayout
        function onControlsAsideChanged() {
            shell.asideMoves += 1;
        }
    }
    Item {
        id: fallback
        objectName: "fallback"
    }
    ModalHost {
        objectName: "strangerDialog"
        title: "A stranger"
    }
    Loader {
        active: shell.withMenuBar
        sourceComponent: MacMenuBar {
            objectName: "macMenuBar"
            actions: shell.actions
        }
    }
}
)";

/// The window a ShellRig shows the Shell in.
enum class ShellWindow : std::uint8_t {
  /// 1280 × 800.
  usual,
  /// Tokens.windowMinimumWidth × windowMinimumHeight.
  narrowest,
};

/// What the rig's network answers: every request, by default with a 404
/// (the update check, the one request the shell can start, is skipped).
using ShellAnswers =
    std::function<providers::FakeResponse(const providers::HttpRequest&)>;

[[nodiscard]] inline ShellAnswers not_found() {
  return [](const providers::HttpRequest&) {
    return providers::FakeResponse{
        .what = providers::FakeAnswer{.status = 404, .body = ""}};
  };
}

/// `dir`'s options over a FakeTransport answering with `answers`: the
/// tests never reach the real network. `made`, if any, is told of it.
[[nodiscard]] inline mov::app::AppServicesOptions shell_options(
    const std::filesystem::path& dir, ShellAnswers answers,
    providers::FakeTransport** made = nullptr) {
  mov::app::AppServicesOptions options =
      mov::app::AppServicesOptions::in_directory(dir);
  options.transport = [answers = std::move(answers), made] {
    auto transport = std::make_unique<providers::FakeTransport>(answers);
    if (made != nullptr) {
      *made = transport.get();
    }
    return transport;
  };
  // Not the machine's.
  options.home_country = view::united_states;
  return options;
}

/// The composition's objects in `dir` and the Shell over its AppState, in
/// `size`. The harness goes first, and the shell with it.
struct ShellRig {
  explicit ShellRig(const std::filesystem::path& dir,
                    ShellWindow size = ShellWindow::usual,
                    ShellAnswers answers = not_found())
      : root{shell_options(dir, std::move(answers), &transport),
             mov::ui::NoMapboxCheck{}} {
    static_cast<void>(require_loaded(harness.load_source(
        shell_in_window,
        {{QStringLiteral("appState"),
          QVariant::fromValue(static_cast<QObject*>(&root.state()))},
         {QStringLiteral("narrowest"), size == ShellWindow::narrowest}})));
    REQUIRE(harness.show());
  }

  [[nodiscard]] QObject& shell() const { return harness.root(); }
  [[nodiscard]] mov::app::AppState& state() { return root.state(); }
  [[nodiscard]] int counter(const char* name) const {
    return shell().property(name).toInt();
  }

  /// The network's, which `root` owns.
  providers::FakeTransport* transport = nullptr;
  mov::ui::CompositionRoot root;
  QuickHarness harness;
};

/// The name screen readers hear for the item with the active focus.
inline QString focused_name(const QuickHarness& harness) {
  QQuickItem* const focused = harness.window().activeFocusItem();
  REQUIRE(focused != nullptr);
  QAccessibleInterface* const node =
      QAccessible::queryAccessibleInterface(focused);
  REQUIRE(node != nullptr);
  return node->text(QAccessible::Name);
}

/// The names Tab reaches, `count` of them.
inline QStringList tab_through(QuickHarness& harness, int count) {
  QStringList names;
  for (int i = 0; i < count; ++i) {
    tab(harness);
    names.push_back(focused_name(harness));
  }
  return names;
}

/// Tabs until `item` has the focus, at most `limit` times.
inline void tab_to(QuickHarness& harness, const QQuickItem& item,
                   int limit = 40) {
  for (int tabs = 0; tabs < limit and not item.hasActiveFocus(); ++tabs) {
    tab(harness);
  }
  REQUIRE(item.hasActiveFocus());
}

/// The commands of a ShellActions (its Command properties), by name.
inline std::map<QString, QObject*> commands_of(const QObject& actions) {
  std::map<QString, QObject*> commands;
  const QMetaObject& meta = *actions.metaObject();
  for (int i = meta.propertyOffset(); i < meta.propertyCount(); ++i) {
    const QMetaProperty property = meta.property(i);
    auto* const command = property.read(&actions).value<QObject*>();
    if (command != nullptr and command->property("keysText").isValid()) {
      commands.emplace(QString::fromLatin1(property.name()), command);
    }
  }
  return commands;
}

/// The shell's ShellActions.
inline QObject& actions_of(const ShellRig& rig) {
  auto* const actions = rig.shell().property("actions").value<QObject*>();
  REQUIRE(actions != nullptr);
  return *actions;
}

/// The shell's command `name`.
inline QObject* command(const ShellRig& rig, const char* name) {
  const std::map<QString, QObject*> commands = commands_of(actions_of(rig));
  const auto found = commands.find(QString::fromLatin1(name));
  INFO("command " << name);
  REQUIRE(found != commands.end());
  return found->second;
}

/// The name in `commands` of `command`.
inline QString name_of(const std::map<QString, QObject*>& commands,
                       const QObject* command) {
  const auto named = std::ranges::find(
      commands, command, &std::pair<const QString, QObject*>::second);
  REQUIRE(named != commands.end());
  return named->first;
}

/// The names of the commands `menu`'s rows run, top to bottom: a
/// CommandRow's or a menu bar item's `command`, a MenuItem's `action`.
/// Separators run none.
inline QStringList menu_commands(QObject& menu,
                                 const std::map<QString, QObject*>& commands) {
  QStringList names;
  const int count = menu.property("count").toInt();
  for (int i = 0; i < count; ++i) {
    QQuickItem* row = nullptr;
    REQUIRE(QMetaObject::invokeMethod(
        &menu, "itemAt", Q_RETURN_ARG(QQuickItem*, row), Q_ARG(int, i)));
    REQUIRE(row != nullptr);
    const QObject* run = row->property("command").value<QObject*>();
    if (run == nullptr) {
      run = row->property("action").value<QObject*>();
    }
    if (run != nullptr) {
      names.push_back(name_of(commands, run));
    }
  }
  return names;
}

}  // namespace mov::test
