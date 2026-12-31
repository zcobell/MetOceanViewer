// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house DateField (src/ui/qml/design/DateField.qml; docs/gui-design.md
// §6.4): the checklist, that it has no picture, and the outlines of a field the
// calendar edits and of a field whose text is not a time, with the error
// as its description.

#include <QColor>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

const QByteArray two_fields = R"(
  DateField {
    objectName: "from"
    width: 180
    Accessible.name: "From"
    text: "Dec 19, 2026 21:12"
    errorText: "Not a date and time"
  }
  DateField {
    objectName: "to"
    x: 200
    width: 180
    Accessible.name: "To"
    text: "Dec 22, 2026 21:12"
  }
)";

QQuickItem* field_outline(const QQuickItem& field) {
  return item_in(field, "dateFieldOutline");
}

}  // namespace

TEST_CASE("DateField is a text field named by its label, without a picture",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_fields));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  EditableText \"From\"\n"
        "  EditableText \"To\"\n");
  QQuickItem* const from = item_named(harness, "from");
  // It would look like a button that opens a calendar.
  CHECK(std::ranges::none_of(from->findChildren<QQuickItem*>(),
                             [](const QQuickItem* item) {
                               return item->property("glyph").isValid();
                             }));
  CHECK(accessible_description(*from).isEmpty());
}

TEST_CASE(
    "Tab reaches DateFields in reading order, the ring on keyboard "
    "focus",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_fields));
  check_tab_order_and_ring(harness, *item_named(harness, "from"),
                           *item_named(harness, "to"));
}

TEST_CASE("A DateField's outlines: the calendar's field, a wrong time",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_fields));
  QQuickItem* const from = item_named(harness, "from");
  CHECK_FALSE(field_outline(*from)->isVisible());
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    REQUIRE(from->setProperty("selected", true));
    CHECK(field_outline(*from)->isVisible());
    CHECK(border_of(*field_outline(*from))->property("color").value<QColor>() ==
          token_color(harness, "accent"));
    REQUIRE(from->setProperty("invalid", true));
    CHECK_FALSE(field_outline(*from)->isVisible());
    CHECK(border_of(*item_in(*from, "fieldBackground"))
              ->property("color")
              .value<QColor>() == token_color(harness, "danger"));
    CHECK(accessible_description(*from) ==
          QStringLiteral("Not a date and time"));
    REQUIRE(from->setProperty("invalid", false));
    REQUIRE(from->setProperty("selected", false));
    CHECK_FALSE(field_outline(*from)->isVisible());
  }
}

TEST_CASE("A disabled DateField is skipped; it is a control's height",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_fields));
  QQuickItem* const from = item_named(harness, "from");
  CHECK(from->height() == token(harness, "controlHeight").toDouble());
  check_target_size(*from);
  check_disabled_is_skipped(harness, *from, *item_named(harness, "to"));
}
