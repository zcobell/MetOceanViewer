// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// High-water marks in the Shell: the row's legend and menu, the dialog that
// edits the classes, and the card of a mark (src/ui/qml/MarkLegend.qml,
// MarksMenu.qml, ClassesDialog.qml, MarkPanel.qml). What the words and the form
// make of a layer is tests/app/test_marks.cpp's, the drawn marks
// test_map_layers.cpp's.

#include <QColor>
#include <QMetaObject>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>

#include "../app/mark_fixtures.hpp"
#include "../app/project_layer_fixtures.hpp"
#include "control_checklist.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/mark_breaks.hpp"
#include "mov/app/mark_classes_form.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/side_panel_state.hpp"
#include "mov/core/hwm.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/mark_ref.hpp"
#include "mov/view/station_ref.hpp"
#include "shell_rig.hpp"

using namespace mov::test;
using namespace std::chrono_literals;

namespace {

/// The part `name` of `dialog`.
[[nodiscard]] QQuickItem& in(QObject& dialog, const char* name) {
  return *item_in(*part(dialog, "contentItem"), name);
}
[[nodiscard]] QString text_of(const QObject& item) {
  return item.property("text").toString();
}

/// The Shell with its Data tab open on a layer of five marks.
struct MarkRig {
  explicit MarkRig(ShellWindow size = ShellWindow::usual)
      : shell{dir.path(), size},
        id{app::add_marks(projects(), QStringLiteral("Ivan"),
                          app::five_marks())} {
    shell.state().sidePanel()->setOpen(true);
    REQUIRE(drive_until(
        [&] { return harness().find(QStringLiteral("classList")) != nullptr; },
        5s));
    // The rows are placed by the next frame's polish: until then a click on one
    // is a click on the last.
    REQUIRE(drive_until(
        [&] { return legend_row(1).y() >= legend_row(0).height(); }, 5s));
  }

  [[nodiscard]] QuickHarness& harness() { return shell.harness; }
  [[nodiscard]] mov::app::ProjectLayerListModel& projects() {
    return *shell.state().projectLayers();
  }
  [[nodiscard]] mov::app::Selection& selection() {
    return *shell.state().selection();
  }
  [[nodiscard]] mov::view::MarkRef mark(std::uint32_t i) const {
    return {.layer = id, .mark = i};
  }
  [[nodiscard]] QQuickItem& row() {
    return *item_named(harness(), "projectRow0");
  }
  /// Row `index` of the legend.
  [[nodiscard]] QQuickItem& legend_row(int index) {
    return *item_in(row(), ("class" + std::to_string(index)).c_str());
  }
  void type(const QString& text) {
    for (const QChar& c : text) {
      harness().press_key(Qt::Key_unknown, Qt::NoModifier, QString{c});
    }
  }
  /// The classes dialog, opened from the legend.
  [[nodiscard]] QObject& open_classes() {
    harness().click(*item_in(row(), "classesButton"));
    QObject* const dialog = popup_named(harness(), "classesDialog");
    REQUIRE(wait_until_opened(*dialog));
    return *dialog;
  }

  ScratchDir dir;
  ShellRig shell;
  mov::view::LayerId id;
};

}  // namespace

TEST_CASE("A layer of marks shows its legend while it is shown",
          "[ui][marks]") {
  MarkRig rig;
  const QString tree = rig.harness().accessibility_tree();
  INFO(tree.toStdString());
  CHECK(tree.contains(QStringLiteral("List \"Modeled less observed, Ivan\"")));
  CHECK(tree.contains(QStringLiteral("ListItem \"below −1.5 m, 0 marks\"")));
  CHECK(tree.contains(QStringLiteral("ListItem \"0.5 to 1.0 m, 2 marks\"")));
  CHECK(tree.contains(QStringLiteral("ListItem \"dry in the model, 1 mark\"")));
  CHECK(tree.contains(QStringLiteral("Button \"Classes of Ivan…\"")));
  // A swatch has its class's color, and its size: neither alone.
  const auto disc = [&](int index) -> const QQuickItem& {
    return *item_in(rig.legend_row(index), "disc");
  };
  const auto ramp = token(rig.harness(), "hwmClasses").value<QList<QColor>>();
  REQUIRE(ramp.size() == 8);
  CHECK(color_of(disc(0)) == ramp[0]);
  CHECK(color_of(disc(7)) == ramp[7]);
  CHECK(disc(0).width() > disc(3).width());
  CHECK(disc(7).width() == disc(0).width());
  CHECK(disc(7).width() == item_in(rig.legend_row(7), "classSwatch")->width());
  CHECK(color_of(disc(8)).alpha() == 0);
  CHECK(border_of(disc(8))->property("color").value<QColor>() ==
        token_color(rig.harness(), "hwmDry"));
  // Each row is tall enough to be hit.
  CHECK(rig.legend_row(0).height() >= minimum_target);

  rig.projects().setShown(0, false);
  CHECK(drive_until(
      [&] {
        return rig.harness().find(QStringLiteral("classList")) == nullptr;
      },
      5s));
}

TEST_CASE("A row of the legend leads to the marks of its class",
          "[ui][marks]") {
  MarkRig rig;
  QuickHarness& harness = rig.harness();
  SECTION("by a click") {
    harness.click(rig.legend_row(5));
    CHECK(rig.selection().mark() == rig.mark(0));
    CHECK_FALSE(focus_ring_shown(rig.legend_row(5)));
    harness.click(rig.legend_row(5));
    CHECK(rig.selection().mark() == rig.mark(3));
    // A class without marks.
    harness.click(rig.legend_row(0));
    CHECK(rig.selection().mark() == rig.mark(3));
  }
  SECTION("by keys, the list one Tab stop") {
    item_in(rig.row(), "classesButton")->forceActiveFocus(Qt::TabFocusReason);
    tab(harness);
    REQUIRE(rig.legend_row(0).hasActiveFocus());
    CHECK(focus_ring_shown(rig.legend_row(0)));
    harness.press_key(Qt::Key_End);
    CHECK(rig.legend_row(8).hasActiveFocus());
    harness.press_key(Qt::Key_Return);
    CHECK(rig.selection().mark() == rig.mark(1));
    harness.press_key(Qt::Key_Up);
    harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    CHECK(rig.selection().mark() == rig.mark(4));
    // To the first and no further; its class has no mark, so the selected one
    // stays.
    harness.press_key(Qt::Key_Home);
    CHECK(rig.legend_row(0).hasActiveFocus());
    harness.press_key(Qt::Key_Up);
    CHECK(rig.legend_row(0).hasActiveFocus());
    harness.press_key(Qt::Key_Return);
    CHECK(rig.selection().mark() == rig.mark(4));
    harness.press_key(Qt::Key_Down);
    harness.press_key(Qt::Key_Down);
    CHECK(rig.legend_row(2).hasActiveFocus());
    harness.press_key(Qt::Key_Return);
    CHECK(rig.selection().mark() == rig.mark(2));
    harness.press_key(Qt::Key_End);
    harness.press_key(Qt::Key_Down);
    CHECK(rig.legend_row(8).hasActiveFocus());
    // Out of it in one step, not through its rows.
    tab(harness);
    CHECK_FALSE(item_in(rig.row(), "classList")->hasActiveFocus());
    CHECK_FALSE(rig.legend_row(8).hasActiveFocus());
  }
}

TEST_CASE("The menu of a layer of marks has no color, use or shift",
          "[ui][marks]") {
  MarkRig rig;
  QuickHarness& harness = rig.harness();
  auto* const menu = rig.row().findChild<QObject*>("marksMenu");
  REQUIRE(menu != nullptr);
  open_from_keyboard(harness, *item_in(rig.row(), "menuButton"), *menu);
  const QString tree = harness.accessibility_tree();
  INFO(tree.toStdString());
  for (const char* const name : {"Rename…", "Classes…", "Zoom to", "Remove"}) {
    INFO(name);
    CHECK(tree.contains(
        QStringLiteral("MenuItem \"%1\"").arg(QString::fromUtf8(name))));
  }
  for (const char* const name :
       {"Color", "Use as", "Units and datum…", "Shift…"}) {
    INFO(name);
    CHECK_FALSE(tree.contains(
        QStringLiteral("MenuItem \"%1\"").arg(QString::fromUtf8(name))));
  }
  // Down to Classes, which opens the dialog; Escape gives the focus back.
  REQUIRE(drive_until(
      [&] {
        harness.press_key(Qt::Key_Down);
        return menu->findChild<QQuickItem*>("classes")->hasActiveFocus();
      },
      5s));
  harness.press_key(Qt::Key_Return);
  QObject* const dialog = popup_named(harness, "classesDialog");
  REQUIRE(wait_until_opened(*dialog));
  harness.press_key(Qt::Key_Escape);
  CHECK(wait_until_closed(*dialog));
  CHECK(drive_until(
      [&] { return item_in(rig.row(), "menuButton")->hasActiveFocus(); }, 5s));
}

TEST_CASE("The classes are edited by keys, and Enter applies them",
          "[ui][marks]") {
  MarkRig rig;
  QuickHarness& harness = rig.harness();
  const QObject& dialog = rig.open_classes();
  CHECK(focused_name(harness) == QStringLiteral("Limit 1 of 7, m"));
  rig.type(QStringLiteral("-3"));
  harness.press_key(Qt::Key_Return);
  CHECK(wait_until_closed(dialog));
  REQUIRE(drive_until(
      [&] {
        return text_of(*item_in(rig.legend_row(0), "classRange")) ==
               QStringLiteral("below −3.0 m");
      },
      10s));
  CHECK(marks_of(rig.projects().layers()[0])->payload().classes().breaks()[0] ==
        app::metres(-3));
  // The rows are the same ones.
  CHECK(text_of(*item_in(rig.legend_row(5), "classCount")) ==
        QStringLiteral("2"));
}

TEST_CASE("A limit that does not rise is refused beside its field",
          "[ui][marks]") {
  MarkRig rig{ShellWindow::narrowest};
  QuickHarness& harness = rig.harness();
  QObject& dialog = rig.open_classes();
  tab(harness);
  CHECK(focused_name(harness) == QStringLiteral("Limit 2 of 7, m"));
  QQuickItem& field = in(dialog, "limit1");
  REQUIRE(QMetaObject::invokeMethod(&field, "selectAll"));
  rig.type(QStringLiteral("-2"));
  const QString why =
      QStringLiteral("This limit must be above the one before it, −1.5.");
  CHECK(text_of(in(dialog, "limitProblem1")) == why);
  CHECK(text_of(in(dialog, "limitProblem0")).isEmpty());
  CHECK(accessible_description(field) == why);
  CHECK(border_of(*part(field, "background"))
            ->property("color")
            .value<QColor>() == token_color(harness, "danger"));
  CHECK_FALSE(in(dialog, "applyButton").isEnabled());
  harness.press_key(Qt::Key_Return);
  CHECK(is_open(dialog));

  harness.click(in(dialog, "resetButton"));
  CHECK(text_of(field) == QStringLiteral("−1"));
  CHECK(text_of(in(dialog, "limitProblem1")).isEmpty());
  CHECK(in(dialog, "applyButton").isEnabled());
  const auto before =
      mov::core::ErrorClasses::defaults(mov::core::MarkUnit::meter);
  harness.click(in(dialog, "cancelButton"));
  CHECK(wait_until_closed(dialog));
  CHECK(marks_of(rig.projects().layers()[0])->payload().classes() == before);
}

TEST_CASE("A wrong limit is announced with its name, and again when reopened",
          "[ui][marks]") {
  MarkRig rig;
  const Announcements announcements;
  const auto last_heard = [&announcements] {
    return announcements.heard().empty() ? QString{}
                                         : announcements.heard().back().message;
  };
  const QString first = QStringLiteral("Limit 1 of 7, m. Enter a number.");
  mov::app::MarkBreaks& limits = *rig.shell.state().markClassesForm()->limits();
  QObject& dialog = rig.open_classes();
  limits.type(0, QStringLiteral("low"));
  CHECK(last_heard() == first);
  // The same words of another limit.
  limits.type(0, QStringLiteral("-3"));
  limits.type(1, QStringLiteral("low"));
  CHECK(last_heard() == QStringLiteral("Limit 2 of 7, m. Enter a number."));
  limits.type(0, QStringLiteral("low"));
  CHECK(last_heard() == first);
  const std::size_t heard = announcements.heard().size();
  // Still wrong, for the same reason: not said at each key.
  limits.type(0, QStringLiteral("lower"));
  CHECK(announcements.heard().size() == heard);

  REQUIRE(QMetaObject::invokeMethod(&dialog, "close"));
  REQUIRE(wait_until_closed(dialog));
  CHECK(announcements.heard().size() == heard);
  static_cast<void>(rig.open_classes());
  CHECK(announcements.heard().size() == heard);
  limits.type(0, QStringLiteral("low"));
  CHECK(announcements.heard().size() == heard + 1);
  CHECK(last_heard() == first);
}

TEST_CASE("The classes dialog closes when its layer goes", "[ui][marks]") {
  MarkRig rig;
  const QObject& dialog = rig.open_classes();
  rig.projects().remove(0);
  CHECK(wait_until_closed(dialog));
}

TEST_CASE("A mark that is clicked while stations are compared", "[ui][marks]") {
  MarkRig rig;
  QuickHarness& harness = rig.harness();
  const auto run =
      app::add_table(rig.projects(), app::run_table(), QStringLiteral("Run"));
  rig.shell.state().compare().set().add(
      mov::view::ProjectStationRef{.layer = run, .station = 0});
  rig.shell.state().comparePanel()->setComparing(true);
  QQuickItem& frame = *item_named(harness, "detailsFrame");
  REQUIRE(drive_until([&] { return frame.isVisible(); }, 5s));
  QQuickItem& button = *item_in(frame, "compareButton");
  CHECK(text_of(button) == QStringLiteral("Leave compare"));

  // The comparison stays; its button leads to the mark, by its name.
  rig.selection().select(rig.mark(0));
  CHECK(item_in(frame, "compareContent")->isVisible());
  CHECK_FALSE(item_in(frame, "markPanel")->isVisible());
  CHECK(button.isVisible());
  CHECK(text_of(button) == QStringLiteral("Back to Mark 1 of ivan_marks.csv"));
  harness.click(button);
  CHECK(drive_until([&] { return item_in(frame, "markPanel")->isVisible(); },
                    5s));
  CHECK_FALSE(item_in(frame, "compareContent")->isVisible());
  CHECK_FALSE(button.isVisible());
}

TEST_CASE("The card closes when the layer of its mark goes", "[ui][marks]") {
  MarkRig rig;
  QuickHarness& harness = rig.harness();
  rig.selection().select(rig.mark(0));
  QQuickItem& frame = *item_named(harness, "detailsFrame");
  REQUIRE(drive_until([&] { return frame.isVisible(); }, 5s));
  item_in(frame, "detailsCloseButton")->forceActiveFocus(Qt::TabFocusReason);
  REQUIRE(item_in(frame, "detailsCloseButton")->hasActiveFocus());
  rig.projects().remove(0);
  CHECK_FALSE(rig.selection().active());
  CHECK(drive_until([&] { return not frame.isVisible(); }, 5s));
  // On to the map, which stands in for it here.
  CHECK(drive_until(
      [&] { return item_named(harness, "fallback")->hasActiveFocus(); }, 5s));
}

TEST_CASE("The card of a mark tells it, and only closes", "[ui][marks]") {
  MarkRig rig{ShellWindow::narrowest};
  QuickHarness& harness = rig.harness();
  rig.selection().select(rig.mark(0));
  QQuickItem& frame = *item_named(harness, "detailsFrame");
  REQUIRE(drive_until([&] { return frame.isVisible(); }, 5s));
  const QString tree = harness.accessibility_tree();
  INFO(tree.toStdString());
  CHECK(tree.contains(QStringLiteral("\"Mark 1 of ivan_marks.csv\"")));
  CHECK(tree.contains(
      QStringLiteral("StaticText \"Error, +0.55 m, 0.5 to 1.0 m\"")));
  CHECK(tree.contains(
      QStringLiteral("StaticText \"Modeled, 3.32 m, from the file\"")));
  CHECK(tree.contains(QStringLiteral(
      "StaticText \"Water over the ground, observed: 2.27 m\"")));
  for (const char* const name :
       {"favoriteButton", "compareButton", "downloadDataButton", "expandButton",
        "queryBar", "detailsPanel"}) {
    INFO(name);
    CHECK_FALSE(item_in(frame, name)->isVisible());
  }

  SECTION("a dry one") {
    rig.selection().select(rig.mark(1));
    CHECK(text_of(*item_in(*item_in(frame, "markHeading"), "cardTitle")) ==
          QStringLiteral("Mark 2 of ivan_marks.csv"));
    CHECK(harness.accessibility_tree().contains(
        QStringLiteral("StaticText \"Error, None, dry in the model\"")));
  }
  SECTION("one whose ground is above the water") {
    auto marks = app::five_marks();
    marks[0].ground = app::metres(3);
    const auto high =
        app::add_marks(rig.projects(), QStringLiteral("High"), marks);
    rig.selection().select(mov::view::MarkRef{.layer = high, .mark = 0});
    CHECK(harness.accessibility_tree().contains(
        QStringLiteral("StaticText \"Ground is above the observed water\"")));
  }
  SECTION("closed") {
    harness.click(*item_in(frame, "detailsCloseButton"));
    CHECK_FALSE(rig.selection().active());
    CHECK(drive_until([&] { return not frame.isVisible(); }, 5s));
  }
  SECTION("a station after it") {
    const auto run =
        app::add_table(rig.projects(), app::run_table(), QStringLiteral("Run"));
    rig.selection().select(
        mov::view::ProjectStationRef{.layer = run, .station = 0});
    CHECK(item_in(frame, "detailsPanel")->isVisible());
    CHECK(item_in(frame, "favoriteButton")->isVisible());
    CHECK_FALSE(item_in(frame, "markPanel")->isVisible());
  }
}
