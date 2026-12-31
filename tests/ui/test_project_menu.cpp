// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The menu of a project layer's row and its dialogs, in the Shell
// (src/ui/qml/ProjectMenu.qml, RenameDialog.qml, UnitsDialog.qml,
// ShiftDialog.qml; docs/phase6-design.md §2.1). What the forms make of an entry
// is tests/app/test_layer_forms.cpp's.

#include <QColor>
#include <QMetaObject>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QVariant>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <string>
#include <utility>
#include <variant>

#include "../app/project_layer_fixtures.hpp"
#include "control_checklist.hpp"
#include "mov/app/comparison_card.hpp"
#include "mov/app/layer_color.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/shift_form.hpp"
#include "mov/app/side_panel_state.hpp"
#include "mov/app/units_form.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/units.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/station_settings.hpp"
#include "shell_rig.hpp"

using namespace mov::test;
using namespace std::chrono_literals;

namespace {

using R = mov::app::ProjectLayerListModel::Role;

/// The part `name` of `dialog`.
[[nodiscard]] QQuickItem& in(QObject& dialog, const char* name) {
  return *item_in(*part(dialog, "contentItem"), name);
}

/// The Shell with its Data panel open on one layer, "Coarse mesh".
struct MenuRig {
  explicit MenuRig(ShellWindow size = ShellWindow::usual)
      : shell{dir.path(), size} {
    shell.state().sidePanel()->setOpen(true);
    static_cast<void>(app::add_table(projects(), app::run_table(),
                                     QStringLiteral("Coarse mesh")));
    REQUIRE(drive_until(
        [&] {
          return harness().find(QStringLiteral("projectRow0")) != nullptr;
        },
        5s));
  }

  [[nodiscard]] QuickHarness& harness() { return shell.harness; }
  [[nodiscard]] mov::app::ProjectLayerListModel& projects() {
    return *shell.state().projectLayers();
  }
  [[nodiscard]] QVariant role(R of) {
    return projects().data(projects().index(0), of);
  }
  [[nodiscard]] const mov::view::StationSettings& settings() {
    return stations_of(projects().layers()[0])->set();
  }
  [[nodiscard]] QQuickItem& button() {
    return *item_in(*item_named(harness(), "projectRow0"), "menuButton");
  }
  [[nodiscard]] QObject& menu() {
    auto* const found = item_named(harness(), "projectRow0")
                            ->findChild<QObject*>("projectMenu");
    REQUIRE(found != nullptr);
    return *found;
  }
  /// The object named `name` in the menu.
  template <class T = QQuickItem>
  [[nodiscard]] T& in_menu(const char* name) {
    INFO(name);
    auto* const found =
        menu().template findChild<T*>(QString::fromLatin1(name));
    REQUIRE(found != nullptr);
    return *found;
  }
  /// Opens the menu by a click and clicks its row `name`.
  void choose(const char* name) {
    harness().click(button());
    REQUIRE(wait_until_opened(menu()));
    harness().click(in_menu(name));
    REQUIRE(wait_until_closed(menu()));
  }
  /// The dialog `name`, once its row has opened it.
  [[nodiscard]] QObject& opened(const char* name) {
    QObject* const dialog = popup_named(harness(), name);
    REQUIRE(wait_until_opened(*dialog));
    return *dialog;
  }
  void type(const QString& text) {
    for (const QChar& c : text) {
      harness().press_key(Qt::Key_unknown, Qt::NoModifier, QString{c});
    }
  }

  ScratchDir dir;
  ShellRig shell;
};

/// The x of `item`'s right side in the window.
[[nodiscard]] double right_end(const QQuickItem& item) {
  return item.mapToScene({item.width(), 0}).x();
}

}  // namespace

TEST_CASE("A layer's row tells its use and datum, and names its menu",
          "[ui][project_menu]") {
  MenuRig rig;
  const QString tree = rig.harness().accessibility_tree();
  INFO(tree.toStdString());
  CHECK(tree.contains(QStringLiteral("\"Options for Coarse mesh\"")));
  CHECK(accessible_description(
            *item_in(*item_named(rig.harness(), "projectRow0"), "eye")) ==
        QStringLiteral("Observations · NAVD88, 2 stations · Sep 16, 2020"));
}

TEST_CASE("A layer's menu by keys: its rows, and a color from the palette",
          "[ui][project_menu]") {
  MenuRig rig;
  QuickHarness& harness = rig.harness();
  open_from_keyboard(harness, rig.button(), rig.menu());
  const std::string tree = harness.accessibility_tree().toStdString();
  INFO(tree);
  for (const char* const name :
       {"Rename…", "Color", "Line style", "Use as", "Units and datum…",
        "Shift…", "Zoom to", "Remove"}) {
    INFO(name);
    CHECK(tree.contains(std::format("MenuItem \"{}\"", name)));
  }
  // Down to Color, which Right opens at its first.
  harness.press_key(Qt::Key_Down);
  harness.press_key(Qt::Key_Down);
  harness.press_key(Qt::Key_Right);
  auto& colors = rig.in_menu<QObject>("colorMenu");
  REQUIRE(wait_until_opened(colors));
  // A name for every color.
  CHECK(colors.property("names").toStringList().size() ==
        colors.property("colors").value<QList<QColor>>().size());
  harness.press_key(Qt::Key_Right);
  harness.press_key(Qt::Key_Down);
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  CHECK(rig.role(R::LayerColorRole).value<mov::app::LayerColor>().slot() == 5);
  CHECK(wait_until_closed(rig.menu()));
  CHECK(rig.button().hasActiveFocus());
}

TEST_CASE("A layer's lines are solid, in long dashes or dotted, from its menu",
          "[ui][project_menu]") {
  MenuRig rig;
  QuickHarness& harness = rig.harness();
  harness.click(rig.button());
  REQUIRE(wait_until_opened(rig.menu()));
  auto& styles = rig.in_menu<QObject>("lineStyleMenu");
  CHECK(styles.property("hint").toString() == QStringLiteral("Solid"));
  open_popup(styles);
  const std::string tree = harness.accessibility_tree().toStdString();
  INFO(tree);
  CHECK(tree.contains("RadioButton \"Solid\" checked"));
  CHECK(tree.contains("RadioButton \"Long dashes\"\n"));
  CHECK(tree.contains("RadioButton \"Dotted\"\n"));
  // Each row draws its line, in the layer's color.
  using mov::view::LinePattern;
  for (const auto& [name, pattern] :
       {std::pair{"solidLine", LinePattern::solid},
        std::pair{"longDashes", LinePattern::long_dashes},
        std::pair{"dottedLine", LinePattern::dotted}}) {
    INFO(name);
    const QQuickItem& sample = *item_in(rig.in_menu(name), "lineSample");
    CHECK(sample.property("linePattern").toInt() == static_cast<int>(pattern));
    CHECK(sample.property("color").value<QColor>() ==
          rig.in_menu<QObject>("colorMenu")
              .property("colors")
              .value<QList<QColor>>()
              .front());
  }
  const QQuickItem& dashes = rig.in_menu("longDashes");
  harness.click(dashes);
  CHECK(rig.settings().line == mov::view::LineStyle::long_dashes);
  CHECK(dashes.property("checked").toBool());
  CHECK_FALSE(rig.in_menu("solidLine").property("checked").toBool());
  CHECK(styles.property("hint").toString() == QStringLiteral("Long dashes"));
}

TEST_CASE("The menu of a layer of predictions says why it has no line style",
          "[ui][project_menu]") {
  MenuRig rig;
  auto& styles = rig.in_menu<QObject>("lineStyleMenu");
  CHECK(styles.property("detail").toString().isEmpty());
  rig.projects().remove(0);
  static_cast<void>(app::add_table(rig.projects(), app::prediction_table(),
                                   QStringLiteral("Tide")));
  REQUIRE(drive_until(
      [&] {
        return rig.harness().accessibility_tree().contains(
            QStringLiteral("\"Options for Tide\""));
      },
      5s));
  auto& none = rig.in_menu<QObject>("lineStyleMenu");
  CHECK_FALSE(none.property("enabled").toBool());
  CHECK(none.property("hint").toString().isEmpty());
  CHECK(none.property("detail").toString() ==
        QStringLiteral("Predictions keep their short dashes"));
  rig.harness().click(rig.button());
  REQUIRE(wait_until_opened(rig.menu()));
  // Its row, the third, shows the reason and tells it to a screen reader.
  QQuickItem* row = nullptr;
  REQUIRE(QMetaObject::invokeMethod(&rig.menu(), "itemAt",
                                    Q_RETURN_ARG(QQuickItem*, row), 2));
  REQUIRE(row != nullptr);
  CHECK(row->property("text").toString() == QStringLiteral("Line style"));
  CHECK_FALSE(row->isEnabled());
  CHECK(accessible_description(*row) ==
        QStringLiteral("Predictions keep their short dashes"));
}

TEST_CASE("A layer is used as a model's from its menu", "[ui][project_menu]") {
  MenuRig rig;
  QuickHarness& harness = rig.harness();
  harness.click(rig.button());
  REQUIRE(wait_until_opened(rig.menu()));
  auto& use = rig.in_menu<QObject>("useMenu");
  CHECK(use.property("hint").toString() == QStringLiteral("Observations"));
  open_popup(use);
  const QQuickItem& model = rig.in_menu("useAsModel");
  CHECK_FALSE(model.property("checked").toBool());
  // One of two, not two switches.
  const std::string tree = harness.accessibility_tree().toStdString();
  INFO(tree);
  CHECK(tree.contains("RadioButton \"Model\"\n"));
  CHECK(tree.contains("RadioButton \"Observations\" checked"));
  harness.click(model);
  CHECK(rig.settings().role == mov::view::LayerRole::model);
  CHECK(model.property("checked").toBool());
  CHECK_FALSE(rig.in_menu("useAsObservations").property("checked").toBool());
  CHECK(use.property("hint").toString() == QStringLiteral("Model"));
}

TEST_CASE("A layer is renamed", "[ui][project_menu]") {
  MenuRig rig;
  QuickHarness& harness = rig.harness();
  rig.choose("rename");
  QObject& dialog = rig.opened("renameDialog");
  QQuickItem& field = in(dialog, "nameField");
  REQUIRE(field.hasActiveFocus());
  CHECK(field.property("text").toString() == QStringLiteral("Coarse mesh"));
  SECTION("typed over, and Enter") {
    rig.type(QStringLiteral("Run 7"));
    harness.press_key(Qt::Key_Return);
    CHECK(rig.role(R::NameRole).toString() == QStringLiteral("Run 7"));
  }
  SECTION("not without a name") {
    REQUIRE(field.setProperty("text", QStringLiteral("  ")));
    harness.press_key(Qt::Key_Return);
    CHECK(is_open(dialog));
    harness.press_key(Qt::Key_Escape);
    CHECK(rig.role(R::NameRole).toString() == QStringLiteral("Coarse mesh"));
  }
  CHECK(wait_until_closed(dialog));
  // The focus is where it came from.
  CHECK(rig.button().hasActiveFocus());
}

TEST_CASE("A layer is shifted, and the shift removed", "[ui][project_menu]") {
  MenuRig rig;
  QuickHarness& harness = rig.harness();
  rig.choose("shift");
  QObject& dialog = rig.opened("shiftDialog");
  // The two amounts are side by side, whichever has a hint.
  CHECK(in(dialog, "amountField").y() == in(dialog, "laterField").y());
  CHECK(dialog.property("title").toString() ==
        QStringLiteral("Shift Coarse mesh"));
  CHECK_FALSE(in(dialog, "removeShiftButton").isVisible());
  CHECK(focused_name(harness) == QStringLiteral("Add to every height, m"));

  rig.type(QStringLiteral("0.12"));
  const auto outcome = [&] {
    return in(dialog, "outcome").property("text").toString();
  };
  CHECK(outcome().startsWith(
      QStringLiteral("At Pensacola, the layer's highest value goes from "
                     "1.82 m to 1.94 m.")));
  // The time, by Tab.
  tab(harness);
  CHECK(focused_name(harness) == QStringLiteral("Make later by, h"));
  rig.type(QStringLiteral("x"));
  CHECK_FALSE(in(dialog, "applyButton").isEnabled());
  CHECK(outcome().startsWith(QStringLiteral("Enter how much later")));
  harness.press_key(Qt::Key_Return);
  CHECK(is_open(dialog));
  harness.press_key(Qt::Key_Backspace);
  rig.type(QStringLiteral("1"));
  harness.press_key(Qt::Key_Return);
  CHECK(wait_until_closed(dialog));
  CHECK(rig.settings().series.later() == 1h);
  CHECK(rig.role(R::ShiftRole).toString() ==
        QStringLiteral("+0.12 m, 1 h later"));
  CHECK(rig.button().hasActiveFocus());

  rig.choose("shift");
  static_cast<void>(rig.opened("shiftDialog"));
  harness.click(in(dialog, "removeShiftButton"));
  // Out of the entries: Apply takes it off.
  CHECK(is_open(dialog));
  CHECK_FALSE(in(dialog, "removeShiftButton").isEnabled());
  CHECK(focused_name(harness) == QStringLiteral("Add to every height, m"));
  CHECK_FALSE(rig.role(R::ShiftRole).toString().isEmpty());
  harness.press_key(Qt::Key_Return);
  CHECK(wait_until_closed(dialog));
  CHECK(rig.role(R::ShiftRole).toString().isEmpty());
}

TEST_CASE("The unit of a shift in time is chosen beside its number",
          "[ui][project_menu]") {
  MenuRig rig{ShellWindow::narrowest};
  QuickHarness& harness = rig.harness();
  rig.choose("shift");
  QObject& dialog = rig.opened("shiftDialog");
  const QQuickItem& time = in(dialog, "laterField");
  QQuickItem& unit = *item_in(time, "unitField");
  CHECK(unit.isVisible());
  // The amount's unit is given.
  CHECK_FALSE(item_in(in(dialog, "amountField"), "unitField")->isVisible());
  CHECK(unit.property("displayText").toString() == QStringLiteral("h"));

  tab(harness);
  rig.type(QStringLiteral("90"));
  tab(harness);
  CHECK(focused_name(harness) == QStringLiteral("Make later by, unit"));
  // Closed, Up takes the unit before.
  harness.press_key(Qt::Key_Up);
  CHECK(unit.property("displayText").toString() == QStringLiteral("min"));
  // The same number, of the other unit.
  auto* const field = time.property("field").value<QQuickItem*>();
  REQUIRE(field != nullptr);
  CHECK(field->property("text").toString() == QStringLiteral("90"));
  backtab(harness);
  CHECK(focused_name(harness) == QStringLiteral("Make later by, min"));
  CHECK(in(dialog, "outcome")
            .property("text")
            .toString()
            .startsWith(QStringLiteral("Every value is 90 min later.")));
  harness.click(in(dialog, "applyButton"));
  CHECK(wait_until_closed(dialog));
  CHECK(rig.settings().series.later() == 90min);
  CHECK(rig.role(R::ShiftRole).toString() == QStringLiteral("90 min later"));

  // A choice that is cancelled is not there the next time.
  rig.choose("shift");
  static_cast<void>(rig.opened("shiftDialog"));
  CHECK(field->property("text").toString() == QStringLiteral("+90"));
  REQUIRE(QMetaObject::invokeMethod(&unit, "activated", Q_ARG(int, 3)));
  CHECK(unit.property("displayText").toString() == QStringLiteral("d"));
  harness.click(in(dialog, "cancelButton"));
  CHECK(wait_until_closed(dialog));
  rig.choose("shift");
  static_cast<void>(rig.opened("shiftDialog"));
  CHECK(unit.property("displayText").toString() == QStringLiteral("min"));
}

TEST_CASE("Heights are put on another datum, and Cancel changes nothing",
          "[ui][project_menu]") {
  // The least window, where the dialog scrolls if it must.
  MenuRig rig{ShellWindow::narrowest};
  QuickHarness& harness = rig.harness();
  rig.choose("shift");
  QObject& dialog = rig.opened("shiftDialog");
  const QQuickItem& datum = in(dialog, "datumField");
  CHECK_FALSE(datum.isEnabled());
  auto& choice = in(dialog, "datumChoice");
  harness.click(*container_item(choice, 1));
  CHECK(choice.property("currentIndex").toInt() == 1);
  CHECK(datum.isEnabled());
  CHECK(datum.property("displayText").toString() == QStringLiteral("Choose"));
  CHECK_FALSE(in(dialog, "applyButton").isEnabled());
  REQUIRE(QMetaObject::invokeMethod(&in(dialog, "datumField"), "activated",
                                    Q_ARG(int, 0)));
  CHECK(datum.property("displayText").toString() != QStringLiteral("Choose"));
  // Not without the difference between the two.
  CHECK_FALSE(in(dialog, "applyButton").isEnabled());
  rig.shell.state().shiftForm()->setAmount(QStringLiteral("0"));
  CHECK(in(dialog, "applyButton").isEnabled());
  harness.click(in(dialog, "cancelButton"));
  CHECK(wait_until_closed(dialog));
  CHECK(rig.role(R::ShiftRole).toString().isEmpty());
}

TEST_CASE("The dialogs open from the run's row in Details too",
          "[ui][project_menu]") {
  MenuRig rig;
  mov::app::ComparisonCard& card = *rig.shell.state().comparisonCard();
  const mov::app::LayerKey layer{rig.projects().layers()[0].id};
  SECTION("what its file leaves out") {
    Q_EMIT card.unitsRequested(layer);
    static_cast<void>(rig.opened("unitsDialog"));
  }
  SECTION("its shift") {
    Q_EMIT card.shiftRequested(layer);
    static_cast<void>(rig.opened("shiftDialog"));
  }
}

TEST_CASE("What a file leaves out is stated", "[ui][project_menu]") {
  MenuRig rig;
  QuickHarness& harness = rig.harness();
  rig.choose("units");
  QObject& dialog = rig.opened("unitsDialog");
  const std::string tree = harness.accessibility_tree().toStdString();
  INFO(tree);
  CHECK(tree.contains("StaticText \"Quantity: Water level\""));
  CHECK(tree.contains("StaticText \"Datum: NAVD88\""));
  // Nothing can be stated of the water level: there is nothing to apply.
  CHECK_FALSE(in(dialog, "applyButton").isVisible());
  CHECK(in(dialog, "cancelButton").property("text").toString() ==
        QStringLiteral("Close"));
  const double end_of_buttons = right_end(in(dialog, "cancelButton"));
  // The series that the file only calls a value.
  auto& series = in(dialog, "columnField");
  REQUIRE(QMetaObject::invokeMethod(&series, "activated", Q_ARG(int, 2)));
  const std::string open_tree = harness.accessibility_tree().toStdString();
  INFO(open_tree);
  CHECK(open_tree.contains("ComboBox \"Unit\""));
  auto* const unit = in(dialog, "unit").findChild<QObject*>("statedPicker");
  REQUIRE(unit != nullptr);
  const auto feet =
      unit->property("model").toStringList().indexOf(QStringLiteral("ft"));
  REQUIRE(feet > 0);
  REQUIRE(QMetaObject::invokeMethod(unit, "activated",
                                    Q_ARG(int, static_cast<int>(feet))));
  // The button has just come: it takes the place at the right end, where
  // Close was.
  const QQuickItem& apply = in(dialog, "applyButton");
  REQUIRE(drive_until(
      [&] { return std::abs(right_end(apply) - end_of_buttons) < 1; }, 5s));
  harness.click(apply);
  CHECK(wait_until_closed(dialog));
  CHECK(rig.settings().series.column(mov::core::ColumnIndex{2}).stated.unit ==
        std::optional<mov::core::Unit>{mov::core::LengthUnit::foot});
}

TEST_CASE("A color of the user's own, and the dialog goes with its layer",
          "[ui][project_menu]") {
  MenuRig rig;
  QuickHarness& harness = rig.harness();
  harness.click(rig.button());
  REQUIRE(wait_until_opened(rig.menu()));
  open_popup(rig.in_menu<QObject>("colorMenu"));
  harness.click(rig.in_menu("ownColor"));
  const auto dialog = [&] {
    return item_named(harness, "projectRow0")
        ->findChild<QObject*>("ownColorDialog");
  };
  REQUIRE(drive_until([&] { return dialog() != nullptr; }, 5s));
  SECTION("chosen") {
    REQUIRE(dialog()->setProperty("selectedColor", QColor{0x12, 0x34, 0x56}));
    REQUIRE(QMetaObject::invokeMethod(dialog(), "accept"));
    CHECK(rig.role(R::LayerColorRole).value<mov::app::LayerColor>().own() ==
          QStringLiteral("#123456"));
    CHECK(drive_until([&] { return dialog() == nullptr; }, 5s));
  }
  SECTION("the layer goes") {
    rig.projects().remove(0);
    CHECK(drive_until(
        [&] { return harness.find(QStringLiteral("projectRow0")) == nullptr; },
        5s));
  }
}

TEST_CASE("A layer removed by keys leaves the focus where it shows",
          "[ui][project_menu]") {
  MenuRig rig;
  QuickHarness& harness = rig.harness();
  static_cast<void>(app::add_table(rig.projects(), app::run_table(),
                                   QStringLiteral("Fine mesh")));
  open_from_keyboard(harness, rig.button(), rig.menu());
  // To the last row.
  REQUIRE(drive_until(
      [&] {
        harness.press_key(Qt::Key_Down);
        return rig.in_menu("remove").hasActiveFocus();
      },
      5s));
  harness.press_key(Qt::Key_Return);
  REQUIRE(drive_until([&] { return rig.projects().count() == 1; }, 5s));
  // On the row that took its place.
  CHECK(drive_until(
      [&] {
        return focused_name(harness) == QStringLiteral("Options for Fine mesh");
      },
      5s));
}

TEST_CASE("A row's facts come with the keyboard's focus, until Escape",
          "[ui][project_menu]") {
  MenuRig rig;
  QuickHarness& harness = rig.harness();
  auto* const row = item_named(harness, "projectRow0");
  auto* const facts = row->findChild<QObject*>("whole");
  REQUIRE(facts != nullptr);
  item_in(*row, "eye")->forceActiveFocus(Qt::TabFocusReason);
  CHECK(wait_until_opened(*facts));
  CHECK(facts->property("text").toString() ==
        QStringLiteral("Coarse mesh · 2 stations · Sep 16, 2020"));
  harness.press_key(Qt::Key_Escape);
  CHECK(wait_until_closed(*facts));
  // And again with the next button.
  tab(harness);
  CHECK(rig.button().hasActiveFocus());
}

TEST_CASE("A row says that later layers cover its stations",
          "[ui][project_menu]") {
  MenuRig rig;
  for (const char* const name : {"b", "c", "d"}) {
    static_cast<void>(app::add_table(rig.projects(), app::run_table(),
                                     QString::fromLatin1(name)));
  }
  const QQuickItem& covered =
      *item_in(*item_named(rig.harness(), "projectRow0"), "covered");
  CHECK(covered.isVisible());
  CHECK(covered.property("text").toString() ==
        QStringLiteral("2 of 2 stations lie under later layers"));
}

TEST_CASE("No text of a layer's dialogs is cut in the least window",
          "[ui][project_menu]") {
  MenuRig rig{ShellWindow::narrowest};
  // Each text that is shown and does not fit its item.
  const auto cut = [](QObject& dialog) {
    QStringList out;
    const auto all = part(dialog, "contentItem")->findChildren<QQuickItem*>();
    for (const QQuickItem* const item : all) {
      if (not item->isVisible() or not item->inherits("QQuickText")) {
        continue;
      }
      const bool too_wide =
          item->property("contentWidth").toReal() > item->width() + 1.0;
      if (item->property("truncated").toBool() or too_wide) {
        out << item->property("text").toString();
      }
    }
    return out.join(QStringLiteral(" | ")).toStdString();
  };
  const auto close = [](QObject& dialog) {
    REQUIRE(QMetaObject::invokeMethod(&dialog, "close"));
    REQUIRE(wait_until_closed(dialog));
  };
  SECTION("shift") {
    rig.choose("shift");
    QObject& dialog = rig.opened("shiftDialog");
    mov::app::ShiftForm& form = *rig.shell.state().shiftForm();
    CHECK(cut(dialog).empty());
    form.setOnAnotherDatum(true);
    form.setDatumIndex(0);
    CHECK(cut(dialog).empty());  // a problem
    form.setAmount(QStringLiteral("0.12"));
    form.setLater(QStringLiteral("-1000.25"));
    form.setLaterUnit(1);
    CHECK(cut(dialog).empty());  // the longest example
    form.setColumn(2);
    CHECK(cut(dialog).empty());  // no datum to leave
    close(dialog);
  }
  SECTION("units and datum") {
    rig.choose("units");
    QObject& dialog = rig.opened("unitsDialog");
    CHECK(cut(dialog).empty());
    rig.shell.state().unitsForm()->setColumn(2);
    CHECK(cut(dialog).empty());
    close(dialog);
  }
  SECTION("rename") {
    rig.choose("rename");
    QObject& dialog = rig.opened("renameDialog");
    CHECK(cut(dialog).empty());
    close(dialog);
  }
}
