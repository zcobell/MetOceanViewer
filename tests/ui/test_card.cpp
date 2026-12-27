// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house Card, solid (src/ui/qml/design/Card.qml; docs/gui-design.md
// §6.4): a named pane, its padding, its surface in both themes.

#include <QList>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QQuickItem>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>

#include "control_checklist.hpp"
#include "mov/test/qt_drive.hpp"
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

/// The shadows under `item`.
QList<QQuickItem*> shadows_in(const QQuickItem& item) {
  QList<QQuickItem*> found = item.findChildren<QQuickItem*>();
  found.removeIf([](const QQuickItem* child) {
    return not child->inherits("QQuickRectangularShadow");
  });
  return found;
}

}  // namespace

// Qt 6.11.3 forgets the item that draws a RectangularShadow
// (src/ui/qml/design/RaisedSurface.qml).
TEST_CASE("A card that goes takes its shadow with it", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  Loader {
    objectName: "loader"
    sourceComponent: Card { Accessible.name: "Details" }
  }
)"));
  QQuickItem* const loader = item_named(harness, "loader");
  const QList<QQuickItem*> shadows = shadows_in(*loader);
  REQUIRE(shadows.size() == 1);
  const QPointer<QObject> drawn =
      shadows.front()->property("material").value<QObject*>();
  REQUIRE_FALSE(drawn.isNull());
  REQUIRE(loader->setProperty("active", false));
  CHECK(drive_until([&] { return drawn.isNull(); }, std::chrono::seconds{5}));
}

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
  const QQuickItem* const face = face_of(*item_named(harness, "card"));
  CHECK(face->property("radius").toInt() ==
        token(harness, "radiusLarge").toInt());
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*face) == token_color(harness, "surface"));
    CHECK(border_of(*face)->property("color") ==
          token_color(harness, "outline"));
  }
}
