// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house Card, solid (src/ui/qml/design/Card.qml; docs/gui-design.md
// §6.4): a named pane, its padding, its surface in both themes.

#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QString>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

const QByteArray card = R"(
  Card {
    objectName: "card"
    Accessible.name: "Details"
    TextLabel { objectName: "content"; text: "Station 8761724" }
  }
)";

}  // namespace

TEST_CASE("Card is a named pane holding its children inside its padding",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, card));
  const QQuickItem* const box = item_named(harness, "card");
  const QQuickItem* const content = item_named(harness, "content");
  const double padding = token(harness, "space4").toDouble();
  CHECK(content->mapToItem(box, QPointF{}) == QPointF{padding, padding});
  CHECK(box->width() == content->width() + 2 * padding);
  CHECK(box->height() == content->height() + 2 * padding);
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Pane \"Details\"\n"
        "    StaticText \"Station 8761724\"\n");
}

TEST_CASE("Card takes its surface and outline from Tokens, in both themes",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, card));
  const QQuickItem* const face =
      item_named(harness, "card")
          ->findChild<QQuickItem*>(QStringLiteral("face"));
  REQUIRE(face != nullptr);
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*face) == token_color(harness, "surfaceSolid"));
    CHECK(face->property("border").value<QObject*>()->property("color") ==
          token_color(harness, "outline"));
    CHECK(face->property("radius").toInt() ==
          token(harness, "radiusLarge").toInt());
  }
}
