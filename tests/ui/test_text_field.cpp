// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house TextField and SearchField (src/ui/qml/design/;
// docs/gui-design.md §6.4): the checklist, the placeholder as name and as
// plain text, the search field's icon, key cap and Escape.

#include <QObject>
#include <QQuickItem>
#include <QString>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

const QByteArray two_fields = R"(
  TextField {
    objectName: "first"
    width: 180
    placeholderText: "Station name"
  }
  SearchField {
    objectName: "second"
    x: 200
    width: 180
    placeholderText: "Search stations"
    shortcutHint: "Ctrl K"
  }
)";

QString text(const QQuickItem& field) {
  return field.property("text").toString();
}

void type(QuickHarness& harness, const QString& characters) {
  for (const QChar character : characters) {
    harness.press_key(static_cast<Qt::Key>(character.toUpper().unicode()),
                      Qt::NoModifier, QString{character});
  }
}

}  // namespace

TEST_CASE("TextField is a Templates field named by its placeholder",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_fields));
  CHECK(item_named(harness, "first")->inherits("QQuickTextField"));
  CHECK(item_named(harness, "second")->inherits("QQuickTextField"));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  EditableText \"Station name\"\n"
        "  EditableText \"Search stations\"\n");
}

TEST_CASE("A TextField's name can be its label's", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  TextField { placeholderText: "e.g. 8761724"; Accessible.name: "Station ID" }
)"));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  EditableText \"Station ID\"\n");
}

TEST_CASE(
    "Tab reaches TextFields in reading order, the ring on keyboard "
    "focus",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_fields));
  check_tab_order_and_ring(harness, *item_named(harness, "first"),
                           *item_named(harness, "second"));
}

TEST_CASE("A TextField takes typed text, its placeholder hidden",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_fields));
  const QQuickItem* const first = item_named(harness, "first");
  const QQuickItem* const placeholder =
      text_item(*first, QStringLiteral("Station name"));
  CHECK(placeholder->isVisible());
  tab(harness);
  type(harness, QStringLiteral("abc"));
  CHECK(text(*first) == QStringLiteral("abc"));
  CHECK_FALSE(placeholder->isVisible());
}

TEST_CASE("A TextField shows markup as typed", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  TextField { objectName: "field"; placeholderText: "<b>bold</b>"; text: "<i>x</i>" }
)"));
  // The placeholder is a TextLabel (the harness checks every text item
  // is plain); the text is a TextInput, which has no markup.
  const QQuickItem* const field = item_named(harness, "field");
  CHECK(text(*field) == QStringLiteral("<i>x</i>"));
  CHECK(harness.non_plain_text().isEmpty());
}

TEST_CASE("A TextField takes its colors from Tokens, in both themes",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_fields));
  const QQuickItem* const first = item_named(harness, "first");
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*first) == token_color(harness, "textPrimary"));
    CHECK(color_of(*part(*first, "background")) ==
          token_color(harness, "surfaceSunken"));
    CHECK(color_of(*text_item(*first, QStringLiteral("Station name"))) ==
          token_color(harness, "textSecondary"));
  }
}

TEST_CASE(
    "A TextField's outline shows on focus and thickens in high "
    "contrast",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_fields));
  QQuickItem* const first = item_named(harness, "first");
  const QObject* const border =
      part(*first, "background")->property("border").value<QObject*>();
  REQUIRE(border != nullptr);
  CHECK(border->property("color").value<QColor>().alpha() == 0);
  harness.click(*first);
  CHECK(border->property("color").value<QColor>() ==
        token_color(harness, "outlineStrong"));
  CHECK(border->property("width").toInt() == 1);
  set_token_input(harness, "highContrast", true);
  CHECK(border->property("width").toInt() == 2);
}

TEST_CASE("A disabled TextField is skipped and takes no text",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_fields));
  QQuickItem* const first = item_named(harness, "first");
  first->setEnabled(false);
  tab(harness);
  CHECK(item_named(harness, "second")->hasActiveFocus());
  harness.click(*first);
  CHECK_FALSE(first->hasActiveFocus());
  CHECK(first->opacity() == token(harness, "disabledOpacity").toDouble());
  CHECK(harness.accessibility_tree().toStdString().starts_with(
      "Window \"\"\n"
      "  EditableText \"Station name\" disabled\n"));
}

TEST_CASE("TextField is a control's height", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_fields));
  const QQuickItem* const first = item_named(harness, "first");
  CHECK(first->height() == token(harness, "controlHeight").toDouble());
  check_target_size(*first);
}

TEST_CASE("SearchField shows its shortcut until it has focus",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_fields));
  QQuickItem* const search = item_named(harness, "second");
  const QQuickItem* const key_cap =
      search->findChild<QQuickItem*>(QStringLiteral("keyCap"));
  REQUIRE(key_cap != nullptr);
  CHECK(key_cap->isVisible());
  CHECK(text_item(*search, QStringLiteral("Ctrl K"))->isVisible());
  harness.click(*search);
  CHECK_FALSE(key_cap->isVisible());
}

TEST_CASE("SearchField's icon takes the accent while it has focus",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_fields));
  QQuickItem* const search = item_named(harness, "second");
  const QQuickItem* const icon =
      text_item(*search, icon_glyph(harness, "search"));
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    item_named(harness, "first")->forceActiveFocus();
    CHECK(color_of(*icon) == token_color(harness, "textSecondary"));
    search->forceActiveFocus();
    CHECK(color_of(*icon) == token_color(harness, "accent"));
  }
}

TEST_CASE("Escape clears a SearchField, then passes on", "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_controls(harness, two_fields + R"(
  Keys.onEscapePressed: clicks += 1
)");
  QQuickItem* const search = item_named(harness, "second");
  harness.click(*search);
  type(harness, QStringLiteral("key"));
  REQUIRE(text(*search) == QStringLiteral("key"));
  harness.press_key(Qt::Key_Escape);
  CHECK(text(*search).isEmpty());
  CHECK(clicks(*root) == 0);
  // Empty: the parent gets it (to close the results).
  harness.press_key(Qt::Key_Escape);
  CHECK(clicks(*root) == 1);
  CHECK(search->hasActiveFocus());
}
