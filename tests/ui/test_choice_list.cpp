// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house ChoiceList and ChoiceRow (src/ui/qml/design/ChoiceList.qml,
// ChoiceRow.qml; docs/gui-design.md §6.4): the checklist for a composite, a
// row's caption, which wraps and stays readable while the row is disabled
// (it says why), the chosen row's look, and that the list leaves its
// currentIndex to its owner.

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>

#include "control_checklist.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

// Three rows, the first chosen, counting the user's choices on the root, then
// a button.
const QByteArray formats_then_button = R"(
  ChoiceList {
    objectName: "formats"
    width: 260
    Accessible.name: "Format"
    onActivated: index => {
      currentIndex = index;
      parent.clicks += 1;
    }
    ChoiceRow { glyph: Icons.table; text: "CSV"; caption: "One row per sample" }
    ChoiceRow { glyph: Icons.description; text: "IMEDS"; caption: "For skill tools" }
    ChoiceRow { glyph: Icons.dataset; text: "netCDF"; caption: "" }
  }
  Button {
    objectName: "after"
    x: 280
    text: "Apply"
  }
)";

const QString why = QStringLiteral(
    "IMEDS holds one series per station, and this station has more. Hide the "
    "others, or export CSV.");

QQuickItem* formats(const QuickHarness& harness) {
  return item_named(harness, "formats");
}

/// The rows, laid out one under the other: a row's height follows its caption,
/// and the column places the rows again before the next frame.
QList<QQuickItem*> rows(const QuickHarness& harness) {
  QList<QQuickItem*> found = container_items(*formats(harness));
  REQUIRE(found.size() == 3);
  REQUIRE(drive_until(
      [&found] {
        return std::ranges::adjacent_find(
                   found, [](const QQuickItem* a, const QQuickItem* b) {
                     return b->y() < a->y() + a->height();
                   }) == found.end();
      },
      std::chrono::seconds{5}));
  return found;
}

/// Row 1 as a format that cannot hold the chart.
QQuickItem& refuse_second(const QuickHarness& harness) {
  QQuickItem* const row = rows(harness)[1];
  row->setEnabled(false);
  REQUIRE(row->setProperty("caption", why));
  return *row;
}

}  // namespace

TEST_CASE("ChoiceList is a named group of radio buttons", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, formats_then_button));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Grouping \"Format\"\n"
        "    RadioButton \"CSV\" checked\n"
        "    RadioButton \"IMEDS\"\n"
        "    RadioButton \"netCDF\"\n"
        "  Button \"Apply\"\n");
  CHECK(accessible_description(*rows(harness)[0]) ==
        QStringLiteral("One row per sample"));
}

TEST_CASE("ChoiceList is one tab stop; Down and Up move within it",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, formats_then_button));
  check_one_tab_stop_with_arrows(harness, *formats(harness), rows(harness),
                                 *item_named(harness, "after"), Qt::Key_Down,
                                 Qt::Key_Up);
}

TEST_CASE("ChoiceList's Right and Left move as Down and Up do",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, formats_then_button));
  check_one_tab_stop_with_arrows(harness, *formats(harness), rows(harness),
                                 *item_named(harness, "after"), Qt::Key_Right,
                                 Qt::Key_Left);
}

TEST_CASE("In a right-to-left layout, Left moves down a ChoiceList",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  LayoutMirroring.enabled: true
  LayoutMirroring.childrenInherit: true
)" + formats_then_button));
  check_one_tab_stop_with_arrows(harness, *formats(harness), rows(harness),
                                 *item_named(harness, "after"), Qt::Key_Left,
                                 Qt::Key_Right);
}

TEST_CASE("A ChoiceList with nothing chosen is reached and chosen by keys",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, formats_then_button));
  QQuickItem& list = *formats(harness);
  REQUIRE(list.setProperty("currentIndex", -1));
  const QList<QQuickItem*> all = rows(harness);
  const auto current = [&list] {
    return list.property("currentIndex").toInt();
  };
  // One stop, the first row that can be chosen; to be there chooses nothing.
  all[0]->setEnabled(false);
  tab(harness);
  CHECK(all[1]->hasActiveFocus());
  CHECK(focus_ring_shown(*all[1]));
  CHECK(current() == -1);
  tab(harness);
  CHECK(item_named(harness, "after")->hasActiveFocus());
  backtab(harness);
  CHECK(all[1]->hasActiveFocus());

  SECTION("Space chooses the row") {
    harness.press_key(Qt::Key_Space);
    CHECK(current() == 1);
  }
  SECTION("an arrow goes on from the row") {
    harness.press_key(Qt::Key_Down);
    CHECK(current() == 2);
    CHECK(all[2]->hasActiveFocus());
  }
}

TEST_CASE("Space, Enter and a click choose a ChoiceRow", "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_controls(harness, formats_then_button);
  tab(harness);
  press_space_and_enter(harness, *root);
  harness.click(*rows(harness)[1]);
  CHECK(clicks(*root) == 4);
  CHECK(formats(harness)->property("currentIndex").toInt() == 1);
}

TEST_CASE("The focus follows a current index set while the list has it",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, formats_then_button));
  tab(harness);
  REQUIRE(formats(harness)->setProperty("currentIndex", 2));
  CHECK(rows(harness)[2]->hasActiveFocus());
  tab(harness);
  CHECK(item_named(harness, "after")->hasActiveFocus());
  REQUIRE(formats(harness)->setProperty("currentIndex", 0));
  CHECK(item_named(harness, "after")->hasActiveFocus());
}

TEST_CASE("ChoiceList leaves its current index to its owner",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  ChoiceList {
    objectName: "formats"
    width: 260
    Accessible.name: "Format"
    currentIndex: parent.clicks > 1 ? 2 : 0
    onActivated: parent.clicks += 1
    ChoiceRow { glyph: Icons.table; text: "CSV"; caption: "" }
    ChoiceRow { glyph: Icons.description; text: "IMEDS"; caption: "" }
    ChoiceRow { glyph: Icons.dataset; text: "netCDF"; caption: "" }
  }
)"));
  const auto checked = [&harness] {
    QList<bool> marks;
    for (const QQuickItem* const row : rows(harness)) {
      marks.push_back(row->property("checked").toBool());
    }
    return marks;
  };
  harness.click(*rows(harness)[1]);
  CHECK(formats(harness)->property("currentIndex").toInt() == 0);
  CHECK(checked() == QList<bool>{true, false, false});
  harness.click(*rows(harness)[1]);
  CHECK(formats(harness)->property("currentIndex").toInt() == 2);
  CHECK(checked() == QList<bool>{false, false, true});
}

TEST_CASE("A disabled ChoiceRow is passed over and says why, undimmed",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, formats_then_button));
  QQuickItem& refused = refuse_second(harness);
  const QQuickItem* const caption = text_item(refused, why);

  harness.click(refused);
  CHECK(formats(harness)->property("currentIndex").toInt() == 0);
  tab(harness);
  harness.press_key(Qt::Key_Down);
  CHECK(rows(harness)[2]->hasActiveFocus());

  CHECK(accessible_description(refused) == why);
  const double dimmed = token(harness, "disabledOpacity").toDouble();
  CHECK(text_item(refused, QStringLiteral("IMEDS"))->opacity() == dimmed);
  for (const QQuickItem* item = caption; item != nullptr;
       item = item->parentItem()) {
    INFO(item->metaObject()->className());
    CHECK(item->opacity() == 1.0);
  }
  for (const bool dark : {false, true}) {
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*caption) == token_color(harness, "textSecondary"));
  }
}

TEST_CASE("A ChoiceRow grows with its caption, which is never cut",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, formats_then_button));
  const double before = rows(harness)[1]->height();
  const double list_before = formats(harness)->height();
  QQuickItem& refused = refuse_second(harness);
  const QQuickItem* const caption = text_item(refused, why);
  REQUIRE(drive_until([&] { return refused.height() > before; },
                      std::chrono::seconds{5}));
  CHECK_FALSE(caption->property("truncated").toBool());
  CHECK(caption->property("lineCount").toInt() > 1);
  const QRectF inside = refused.mapRectFromItem(
      caption, QRectF{0, 0, caption->width(), caption->height()});
  CHECK(QRectF(0, 0, refused.width(), refused.height()).contains(inside));
  // The list with it, and the next row after it.
  CHECK(drive_until(
      [&] {
        return formats(harness)->height() - list_before ==
               refused.height() - before;
      },
      std::chrono::seconds{5}));
  CHECK(rows(harness)[2]->y() >= refused.y() + refused.height());
  for (const QQuickItem* const row : rows(harness)) {
    CHECK(row->width() == formats(harness)->width());
    check_target_size(*row);
  }
}

TEST_CASE("The chosen ChoiceRow is tinted and has a check mark",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, formats_then_button));
  const QList<QQuickItem*> all = rows(harness);
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*part(*all[0], "background")) ==
          token_color(harness, "accentSoft"));
    CHECK(color_of(*part(*all[1], "background")).alpha() == 0);
    // On the tint, the caption in the color that is readable there.
    CHECK(color_of(*text_item(*all[0], QStringLiteral("One row per sample"))) ==
          token_color(harness, "textPrimary"));
  }
  CHECK(icon_of(harness, *all[0], "check")->isVisible());
  CHECK_FALSE(icon_of(harness, *all[1], "check")->isVisible());
}

TEST_CASE("The chosen ChoiceRow's outline thickens in high contrast",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, formats_then_button));
  check_outline_thickens(harness, *part(*rows(harness)[0], "background"));
}

TEST_CASE("A ChoiceRow shows hover and press", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, formats_then_button));
  check_state_layer(harness, *rows(harness)[1]);
}

TEST_CASE("A disabled ChoiceList is skipped and ignores clicks",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, formats_then_button));
  check_disabled_is_skipped(harness, *formats(harness),
                            *item_named(harness, "after"), rows(harness)[1]);
  CHECK(formats(harness)->property("currentIndex").toInt() == 0);
}

// In a list, as every row is. With no ChoiceList in the engine, Qt 6.11.3 has
// no QMetaObject for the row's `as ChoiceList` and calls a member of the null
// pointer: harmless, the cast is null, but UBSan stops the program (asan-qt).
TEST_CASE("A ChoiceRow needs a glyph, a text and a caption", "[ui][controls]") {
  check_requires(R"(ChoiceList { ChoiceRow { text: "CSV"; caption: "" } })",
                 "glyph");
  check_requires(
      R"(ChoiceList { ChoiceRow { glyph: Icons.table; caption: "" } })",
      "text");
  check_requires(
      R"(ChoiceList { ChoiceRow { glyph: Icons.table; text: "CSV" } })",
      "caption");
}
