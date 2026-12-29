// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Add data dialog in the Shell (src/ui/qml/AddDataDialog.qml,
// AddFileList.qml, AddDataPane.qml and the fields of each form;
// docs/phase6-design.md §2.1): the list and its keys, the pane of the selected
// file, Add and Add all, and where the focus goes. What the forms make of an
// entry is tests/app/test_add_data.cpp's.

#include <QList>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>

#include "control_checklist.hpp"
#include "mov/app/add_data.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/marks_options.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selected_file.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "save_frame.hpp"
#include "shell_rig.hpp"

using namespace mov::test;
using namespace std::chrono_literals;

namespace {

/// The Shell with the dialog open on `files` of tests/fixtures, each as far as
/// it gets without the user.
struct DialogRig {
  explicit DialogRig(std::initializer_list<std::string_view> files,
                     ShellWindow size = ShellWindow::usual)
      : shell{dir.path(), size} {
    QList<QUrl> urls;
    for (const std::string_view file : files) {
      urls.push_back(QUrl::fromLocalFile(
          QString::fromStdU16String(fixture(file).u16string())));
    }
    add().addFiles(urls);
    settle();
    REQUIRE(wait_until_opened(dialog()));
  }

  [[nodiscard]] QuickHarness& harness() { return shell.harness; }
  [[nodiscard]] mov::app::AddData& add() { return *shell.state().addData(); }
  [[nodiscard]] QObject& dialog() {
    return *popup_named(harness(), "addDataDialog");
  }
  [[nodiscard]] QQuickItem& item(const char* name) {
    return *item_in(*part(dialog(), "contentItem"), name);
  }
  /// Row `row` of the list, as it is pressed.
  [[nodiscard]] QQuickItem& row(int row) {
    return *item_in(item(("addFile" + std::to_string(row)).c_str()),
                    "openFile");
  }
  [[nodiscard]] QString text(const char* name) {
    return item(name).property("text").toString();
  }
  void settle() {
    REQUIRE(drive_until([&] { return add().pendingCount() == 0; }, 30s));
  }

  ScratchDir dir;
  ShellRig shell;
};

constexpr std::string_view marks = "io/hwm/hwm_header.csv";
constexpr std::string_view more_marks = "io/hwm/hwm_dry_marks.csv";
constexpr std::string_view broken = "io/imeds/bad_date.imeds";
constexpr std::string_view gauges = "io/imeds/msl_small.imeds";

}  // namespace

TEST_CASE("A file of marks is added from its pane", "[ui][add_data]") {
  const auto size = GENERATE(ShellWindow::usual, ShellWindow::narrowest);
  DialogRig rig{{marks, gauges}, size};
  QuickHarness& harness = rig.harness();
  CHECK(rig.dialog().property("subtitle").toString() ==
        QStringLiteral("1 file needs options · 1 added"));
  CHECK(rig.text("paneTitle") == QStringLiteral("hwm_header.csv"));
  CHECK(rig.text("paneKind") == QStringLiteral("High-water marks"));
  CHECK(rig.item("marksFields").isVisible());
  CHECK_FALSE(rig.item("paneStatus").isVisible());
  // One file: there is no other to add with it.
  CHECK_FALSE(rig.item("addAllButton").isVisible());
  CHECK(rig.text("doneButton") == QStringLiteral("Close"));
  // Everything is inside the window.
  for (const char* const name : {"addButton", "addMoreButton", "marksUnit"}) {
    INFO(name);
    const QQuickItem& item = rig.item(name);
    CHECK(harness.window().contentItem()->contains(
        item.mapToScene({item.width(), item.height()})));
  }
  harness.click(*container_item(rig.item("marksUnit"), 0));
  CHECK(rig.add().marks()->unitIndex() == 0);
  harness.click(rig.item("addButton"));
  rig.settle();
  CHECK(rig.shell.state().projectLayers()->count() == 2);
  // Nothing is asked any more: Done, and the pane says how it went.
  CHECK(rig.text("doneButton") == QStringLiteral("Done"));
  CHECK_FALSE(rig.item("addButton").isVisible());
  CHECK_FALSE(rig.item("marksFields").isVisible());
  CHECK(rig.text("paneStatus") == QStringLiteral("Added, with a warning"));
  CHECK(rig.item("message").isVisible());
  CHECK(is_open(rig.dialog()));
}

TEST_CASE("Add data's dialog by keys and to a screen reader",
          "[ui][add_data]") {
  DialogRig rig{{broken, marks, more_marks}, ShellWindow::narrowest};
  QuickHarness& harness = rig.harness();
  const QString tree = harness.accessibility_tree();
  INFO(tree.toStdString());
  CHECK(tree.contains(QStringLiteral("List \"Files\"")));
  CHECK(tree.contains(QStringLiteral("ListItem \"hwm_header.csv\" selected")));
  CHECK(tree.contains(QStringLiteral("Heading \"hwm_header.csv\"")));
  CHECK(tree.contains(QStringLiteral("Grouping \"Unit of the heights\"")));
  CHECK(accessible_description(rig.row(1)) ==
        QStringLiteral("High-water marks · Needs options"));

  // The list is one stop, its selected row; the arrows go to another.
  tab_to(harness, rig.row(1));
  CHECK(focus_ring_shown(rig.row(1)));
  harness.press_key(Qt::Key_Up);
  CHECK(rig.row(0).hasActiveFocus());
  CHECK(rig.add().selected()->row() == 0);
  CHECK(rig.item("message").isVisible());
  CHECK_FALSE(rig.item("addButton").isEnabled());
  harness.press_key(Qt::Key_Up);
  CHECK(rig.row(0).hasActiveFocus());
  harness.press_key(Qt::Key_End);
  CHECK(rig.row(2).hasActiveFocus());
  harness.press_key(Qt::Key_Home);
  harness.press_key(Qt::Key_Down);
  CHECK(rig.row(1).hasActiveFocus());
  // Then the pane's fields, and the footer.
  tab(harness);
  CHECK(focused_name(harness) == QStringLiteral("m"));
  harness.press_key(Qt::Key_Left);
  CHECK(rig.add().marks()->unitIndex() == 0);
  CHECK(tab_through(harness, 5) ==
        QStringList{QStringLiteral("More"), QStringLiteral("Add more…"),
                    QStringLiteral("Close"), QStringLiteral("Add all"),
                    QStringLiteral("Add")});
  harness.press_key(Qt::Key_Return);
  // The next one's options are complete: Add keeps the focus.
  CHECK(rig.add().selected()->row() == 2);
  CHECK(rig.item("addButton").hasActiveFocus());
  harness.press_key(Qt::Key_Return);
  // Nothing more to add: the focus goes to Done, which Return presses.
  CHECK(rig.item("doneButton").hasActiveFocus());
  CHECK(focus_ring_shown(rig.item("doneButton")));
  rig.settle();
  CHECK(rig.shell.state().projectLayers()->count() == 2);
  harness.press_key(Qt::Key_Return);
  CHECK(wait_until_closed(rig.dialog()));
}

TEST_CASE("The classes of marks are under More", "[ui][add_data][marks]") {
  const auto size = GENERATE(ShellWindow::usual, ShellWindow::narrowest);
  DialogRig rig{{marks}, size};
  QuickHarness& harness = rig.harness();
  const QQuickItem& more = rig.item("marksMore");
  CHECK_FALSE(rig.item("marksClasses").isVisible());
  tab_to(harness, more);
  harness.press_key(Qt::Key_Space);
  CHECK(rig.item("marksClasses").isVisible());
  CHECK(tab_through(harness, 2) ==
        QStringList{QStringLiteral("Reset the classes"),
                    QStringLiteral("Limit 1 of 7, m")});
  // The first limit above the second: Add waits, and the field says why.
  QQuickItem& second = rig.item("limit1");
  harness.press_key(Qt::Key_A, Qt::ControlModifier);
  harness.press_key(Qt::Key_1, Qt::NoModifier, QStringLiteral("1"));
  CHECK(second.property("invalid").toBool());
  CHECK_FALSE(rig.text("limitProblem1").isEmpty());
  CHECK(accessible_description(second) == rig.text("limitProblem1"));
  CHECK_FALSE(rig.item("addButton").isEnabled());
  // What is wrong stays in sight.
  harness.click(more);
  CHECK(rig.item("marksClasses").isVisible());
  harness.click(rig.item("resetClasses"));
  CHECK(rig.item("addButton").isEnabled());
  CHECK_FALSE(rig.item("marksClasses").isVisible());
}

TEST_CASE("A file under way is cancelled in its row", "[ui][add_data]") {
  GlobalPool pool{2};
  DialogRig rig{{marks}};
  CHECK_FALSE(item_in(rig.item("addFile0"), "cancelButton")->isVisible());
  pool.hold(2);
  REQUIRE(drive_until([&] { return pool.holding() == 2; }, 30s));
  rig.harness().click(rig.item("addButton"));
  const QQuickItem& cancel = *item_in(rig.item("addFile0"), "cancelButton");
  REQUIRE(cancel.isVisible());
  CHECK(rig.item("progress").isVisible());
  rig.harness().click(cancel);
  // Back at its options.
  CHECK(rig.item("marksFields").isVisible());
  CHECK_FALSE(cancel.isVisible());
  pool.release();
}

TEST_CASE("Pictures of the Add data dialog", "[.][screenshot][add_data]") {
  const auto size = GENERATE(ShellWindow::usual, ShellWindow::narrowest);
  DialogRig rig{{marks, more_marks, gauges, broken}, size};
  using Theme = mov::app::Appearance::Theme;
  for (const auto& [theme, word] :
       {std::pair{Theme::Light, "light"}, std::pair{Theme::Dark, "dark"}}) {
    rig.shell.state().appearance()->setTheme(theme);
    set_token_input(rig.harness(), "dark", theme == Theme::Dark);
    const std::string name = std::string{"add-data-marks-"} +
                             (size == ShellWindow::narrowest ? "small-" : "") +
                             word + ".png";
    save_frame(rig.harness(), name.c_str());
    // With its classes.
    rig.item("marksMore").setProperty("checked", true);
    save_frame(rig.harness(), ("more-" + name).c_str());
    rig.item("marksMore").setProperty("checked", false);
  }
}
