// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house FocusRing (src/ui/qml/design/FocusRing.qml; docs/gui-design.md
// §6.4): where it draws, its color in both themes, its width in high
// contrast. The controls' tests check that each binds it to visualFocus.

#include <QObject>
#include <QQuickItem>
#include <QString>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

const QByteArray ringed_box = R"(
  Rectangle {
    objectName: "box"
    x: 20
    y: 20
    width: 100
    height: 40
    radius: 10
    FocusRing { radius: parent.radius }
  }
)";

}  // namespace

TEST_CASE("FocusRing outlines its parent just outside it", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, ringed_box));
  const QQuickItem* const box = item_named(harness, "box");
  const QQuickItem* const ring =
      box->findChild<QQuickItem*>(QStringLiteral("focusRing"));
  REQUIRE(ring != nullptr);
  REQUIRE(ring->childItems().size() == 1);
  const QQuickItem* const outline = ring->childItems().front();
  const double width = token(harness, "focusRingWidth").toDouble();
  CHECK(outline->x() == -width);
  CHECK(outline->y() == -width);
  CHECK(outline->width() == box->width() + 2 * width);
  CHECK(outline->height() == box->height() + 2 * width);
  CHECK(outline->property("radius").toDouble() == 10 + width);
  CHECK(color_of(*outline).alpha() == 0);
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(border_of(*outline)->property("color") ==
          token_color(harness, "focusRing"));
  }
}

TEST_CASE(
    "FocusRing is 2 px, 3 px in high contrast, and hidden from screen "
    "readers",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, ringed_box));
  const QQuickItem* const box = item_named(harness, "box");
  CHECK(focus_ring_width(*box) == 2);
  set_token_input(harness, "highContrast", true);
  CHECK(focus_ring_width(*box) == 3);
  CHECK(harness.accessibility_tree().toStdString() == "Window \"\"\n");
}
