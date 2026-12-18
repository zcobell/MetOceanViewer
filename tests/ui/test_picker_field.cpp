// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house PickerField (src/ui/qml/design/PickerField.qml;
// docs/gui-design.md §6.4): the checklist, its list opened from the
// keyboard and the mouse, and its colors in both themes. A test that opens
// the list has the harness check its options' text too.

#include <QColor>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>

#include "control_checklist.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;
using namespace std::chrono_literals;

namespace {

// A field of three datums, counting the user's choices on the root, then a
// button.
const QByteArray datum_then_button = R"(
  property int lastActivated: -1
  PickerField {
    objectName: "datum"
    width: 240
    Accessible.name: "Vertical datum"
    glyph: Icons.info
    detail: "Mean lower low water"
    model: ["MLLW", "<b>NAVD88</b>", "MSL"]
    onActivated: index => {
      parent.clicks += 1;
      parent.lastActivated = index;
    }
  }
  Button {
    objectName: "after"
    x: 260
    text: "Apply"
  }
)";

QQuickItem* datum(const QuickHarness& harness) {
  return item_named(harness, "datum");
}

QObject* list(const QuickHarness& harness) {
  auto* const popup = datum(harness)->property("popup").value<QObject*>();
  REQUIRE(popup != nullptr);
  return popup;
}

/// The option `index` of the list, or null while the list has not made it.
QQuickItem* option_at(const QuickHarness& harness, int index) {
  QQuickItem* const view = part(*list(harness), "contentItem");
  QQuickItem* option = nullptr;
  REQUIRE(QMetaObject::invokeMethod(view, "itemAtIndex",
                                    Q_RETURN_ARG(QQuickItem*, option),
                                    Q_ARG(int, index)));
  return option;
}

int option_count(const QuickHarness& harness) {
  return datum(harness)->property("count").toInt();
}

/// Waits for the list to open, then for its options, which it makes once
/// it has its size, in the next frame.
void require_list_open(const QuickHarness& harness) {
  REQUIRE(wait_until_opened(*list(harness)));
  REQUIRE(drive_until(
      [&harness] {
        return option_at(harness, option_count(harness) - 1) != nullptr;
      },
      5s));
}

int current_index(const QuickHarness& harness) {
  return datum(harness)->property("currentIndex").toInt();
}

/// The options in the open list, in order.
QList<QQuickItem*> options(const QuickHarness& harness) {
  QList<QQuickItem*> found;
  for (int i = 0; i < option_count(harness); ++i) {
    QQuickItem* const option = option_at(harness, i);
    REQUIRE(option != nullptr);
    found.push_back(option);
  }
  return found;
}

}  // namespace

TEST_CASE(
    "PickerField is a combo box named by its label, its value and detail "
    "described",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, datum_then_button));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  ComboBox \"Vertical datum\"\n"
        "  Button \"Apply\"\n");
  CHECK(accessible_description(*datum(harness)) ==
        QStringLiteral("MLLW, Mean lower low water"));
}

TEST_CASE("An unnamed PickerField is named by its value, not described twice",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(
      harness, R"(PickerField { objectName: "datum"; model: ["MLLW"] })"));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  ComboBox \"MLLW\"\n");
  CHECK(accessible_description(*datum(harness)).isEmpty());
  REQUIRE(datum(harness)->setProperty("detail",
                                      QStringLiteral("Mean lower low water")));
  CHECK(accessible_description(*datum(harness)) ==
        QStringLiteral("Mean lower low water"));
}

TEST_CASE("A PickerField shows its model's textRole, in the field and the list",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  PickerField {
    objectName: "datum"
    width: 240
    Accessible.name: "Vertical datum"
    textRole: "name"
    model: ListModel {
      ListElement { name: "Mean lower low water"; code: "MLLW" }
      ListElement { name: "Mean sea level"; code: "MSL" }
    }
  }
)"));
  QQuickItem* const field = datum(harness);
  CHECK(text_item(*part(*field, "contentItem"),
                  QStringLiteral("Mean lower low water"))
            ->isVisible());
  CHECK(accessible_description(*field) ==
        QStringLiteral("Mean lower low water"));
  harness.click(*field);
  require_list_open(harness);
  const QList<QQuickItem*> all = options(harness);
  REQUIRE(all.size() == 2);
  CHECK(all[0]->property("text") == QStringLiteral("Mean lower low water"));
  CHECK(all[1]->property("text") == QStringLiteral("Mean sea level"));
  CHECK(harness.accessibility_tree().contains(
      QStringLiteral("ListItem \"Mean sea level\"")));
}

TEST_CASE(
    "Tab reaches a PickerField in reading order, the ring on keyboard "
    "focus",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, datum_then_button));
  check_tab_order_and_ring(harness, *datum(harness),
                           *item_named(harness, "after"));
}

TEST_CASE("Space and Enter open the list; Escape closes it, the field focused",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, datum_then_button));
  tab(harness);
  for (const ActivationKey& key : activation_keys) {
    INFO("key " << key.name);
    press(harness, key);
    require_list_open(harness);
    harness.press_key(Qt::Key_Escape);
    CHECK(wait_until_closed(*list(harness)));
    CHECK(datum(harness)->hasActiveFocus());
    CHECK(current_index(harness) == 0);
  }
  CHECK(clicks(harness.root()) == 0);
}

TEST_CASE("In the open list, Down highlights and Enter chooses, activated",
          "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_controls(harness, datum_then_button);
  tab(harness);
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  require_list_open(harness);
  const QList<QQuickItem*> all = options(harness);
  // The current value is highlighted first; the ring marks the keys' place.
  CHECK(all[0]->property("highlighted").toBool());
  harness.press_key(Qt::Key_Down);
  CHECK(all[1]->property("highlighted").toBool());
  CHECK_FALSE(all[0]->property("highlighted").toBool());
  CHECK(focus_ring_shown(*all[1]));
  CHECK_FALSE(focus_ring_shown(*all[0]));
  CHECK(current_index(harness) == 0);
  harness.press_key(Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
  CHECK(wait_until_closed(*list(harness)));
  CHECK(current_index(harness) == 1);
  CHECK(clicks(*root) == 1);
  CHECK(root->property("lastActivated").toInt() == 1);
  CHECK(datum(harness)->hasActiveFocus());
  // The value is shown as typed, markup and all.
  CHECK(text_item(*part(*datum(harness), "contentItem"),
                  QStringLiteral("<b>NAVD88</b>"))
            ->isVisible());
  CHECK(accessible_description(*datum(harness)) ==
        QStringLiteral("<b>NAVD88</b>, Mean lower low water"));
}

TEST_CASE("A click opens the list; a click on an option chooses it",
          "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_controls(harness, datum_then_button);
  harness.click(*datum(harness));
  require_list_open(harness);
  check_drawn_in_window(harness, *list(harness));
  // Every option is there, not only the current one.
  CHECK(harness.accessibility_tree().contains(
      QStringLiteral("ListItem \"MSL\"")));
  // From the mouse: no ring on the field or the options.
  CHECK_FALSE(focus_ring_shown(*datum(harness)));
  harness.hover(*options(harness)[2]);
  CHECK(options(harness)[2]->property("highlighted").toBool());
  CHECK_FALSE(focus_ring_shown(*options(harness)[2]));
  harness.click(*options(harness)[2]);
  CHECK(wait_until_closed(*list(harness)));
  CHECK(current_index(harness) == 2);
  CHECK(root->property("lastActivated").toInt() == 2);
}

TEST_CASE("Closed, Down and Up choose the next and previous value",
          "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_controls(harness, datum_then_button);
  tab(harness);
  harness.press_key(Qt::Key_Down);
  CHECK(current_index(harness) == 1);
  harness.press_key(Qt::Key_Up);
  CHECK(current_index(harness) == 0);
  CHECK(clicks(*root) == 2);
  CHECK_FALSE(is_open(*list(harness)));
}

TEST_CASE("PickerField takes its colors from Tokens, list open, in both themes",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, datum_then_button));
  QQuickItem* const field = datum(harness);
  harness.click(*field);
  require_list_open(harness);
  const QList<QQuickItem*> all = options(harness);
  const QQuickItem* const face = face_of(*list(harness));
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*part(*field, "background")) ==
          token_color(harness, "surfaceSunken"));
    // The field's own text: its contentItem's (the list's is the field's
    // too).
    const QQuickItem* const shown = part(*field, "contentItem");
    CHECK(color_of(*text_item(*shown, QStringLiteral("MLLW"))) ==
          token_color(harness, "textPrimary"));
    CHECK(
        color_of(*text_item(*shown, QStringLiteral("Mean lower low water"))) ==
        token_color(harness, "textTertiary"));
    CHECK(color_of(*part(*field, "indicator")) ==
          token_color(harness, "textTertiary"));
    CHECK(color_of(*face) == token_color(harness, "surfaceSolid"));
    // The current option, highlighted, carries the check.
    CHECK(color_of(*part(*all[0], "background")) ==
          token_color(harness, "surfaceHover"));
    CHECK(color_of(*icon_of(harness, *all[0], "check")) ==
          token_color(harness, "textAccent"));
    CHECK(color_of(*part(*all[1], "background")).alpha() == 0);
    CHECK(color_of(*text_item(*all[1], QStringLiteral("<b>NAVD88</b>"))) ==
          token_color(harness, "textPrimary"));
  }
}

TEST_CASE("A PickerField is outlined while hovered or focused",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, datum_then_button));
  const QObject* const border = border_of(*part(*datum(harness), "background"));
  CHECK(border->property("color").value<QColor>().alpha() == 0);
  harness.hover(*datum(harness));
  CHECK(border->property("color") == token_color(harness, "outlineStrong"));
  harness.hover(QPointF{-1.0, -1.0});  // outside the window
  CHECK(border->property("color").value<QColor>().alpha() == 0);
  tab(harness);
  CHECK(border->property("color") == token_color(harness, "outlineStrong"));
}

TEST_CASE("A PickerField's outline thickens in high contrast",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, datum_then_button));
  check_outline_thickens(harness, *part(*datum(harness), "background"));
}

TEST_CASE("A disabled PickerField is skipped and ignores clicks",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, datum_then_button));
  check_disabled_is_skipped(harness, *datum(harness),
                            *item_named(harness, "after"));
  CHECK_FALSE(list(harness)->property("visible").toBool());
}

TEST_CASE("PickerField is a control's height and a large enough target",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, datum_then_button));
  CHECK(datum(harness)->height() == token(harness, "controlHeight").toDouble());
  check_target_size(*datum(harness));
}

TEST_CASE(
    "In a dialog, Escape closes the open list, then the dialog, focus "
    "returning each time",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  Button { objectName: "opener"; text: "Settings" }
  DialogFrame {
    objectName: "dialog"
    title: "Settings"
    PickerField {
      objectName: "datum"
      width: 240
      Accessible.name: "Vertical datum"
      model: ["MLLW", "NAVD88", "MSL"]
    }
  }
)",
                                  {.width = 640, .height = 400}));
  QQuickItem* const opener = item_named(harness, "opener");
  tab(harness);
  REQUIRE(opener->hasActiveFocus());
  QObject* const dialog = popup_named(harness, "dialog");
  open_popup(*dialog);
  open_from_keyboard(harness, *datum(harness), *list(harness));
  require_list_open(harness);
  // The first Escape is the list's: the dialog stays, the field focused.
  harness.press_key(Qt::Key_Escape);
  CHECK(wait_until_closed(*list(harness)));
  CHECK(is_open(*dialog));
  CHECK(datum(harness)->hasActiveFocus());
  // The second is the dialog's: the focus goes back to its opener.
  harness.press_key(Qt::Key_Escape);
  CHECK(wait_until_closed(*dialog));
  CHECK(opener->hasActiveFocus());
  CHECK(current_index(harness) == 0);
}
