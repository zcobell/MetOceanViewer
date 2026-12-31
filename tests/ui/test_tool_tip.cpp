// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house ToolTip (src/ui/qml/design/ToolTip.qml; docs/gui-design.md
// §6.4): its delay, place, role and name, and colors in both themes.
// IconButton's test covers a tooltip on its control, Escape included.

#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>

#include "control_checklist.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;
using namespace std::chrono_literals;

namespace {

const QByteArray tool_tip_on_box = R"(
  Rectangle {
    objectName: "box"
    x: 150
    y: 100
    width: 80
    height: 30
    ToolTip {
      objectName: "tip"
      text: "<b>Water level</b>"
    }
  }
)";

QObject* tool_tip(const QuickHarness& harness) {
  QObject* const tip = harness.find_object(QStringLiteral("tip"));
  REQUIRE(tip != nullptr);
  return tip;
}

bool opened(const QObject& tip) { return tip.property("opened").toBool(); }

}  // namespace

TEST_CASE("ToolTip opens after Tokens.toolTipDelay", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, tool_tip_on_box));
  QObject* const tip = tool_tip(harness);
  CHECK(tip->property("delay").toInt() ==
        token(harness, "toolTipDelay").toInt());
  REQUIRE(tip->setProperty("visible", true));
  CHECK_FALSE(opened(*tip));
  CHECK(drive_until([tip] { return opened(*tip); }, 5s));
}

TEST_CASE("An open ToolTip is announced, its markup as plain text",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, tool_tip_on_box));
  QObject* const tip = tool_tip(harness);
  REQUIRE(tip->setProperty("visible", true));
  REQUIRE(drive_until([tip] { return opened(*tip); }, 5s));
  CHECK(part(*tip, "contentItem")->property("textFormat").toInt() ==
        Qt::PlainText);
  CHECK(harness.non_plain_text().isEmpty());
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  ToolTip \"<b>Water level</b>\"\n");
}

TEST_CASE("A long ToolTip takes more lines", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, tool_tip_on_box));
  QObject* const tip = tool_tip(harness);
  const double line = tip->property("implicitHeight").toDouble();
  REQUIRE(tip->setProperty(
      "text", QStringLiteral("Highest observed ").repeated(20).trimmed()));
  REQUIRE(tip->setProperty("visible", true));
  REQUIRE(drive_until([tip] { return opened(*tip); }, 5s));
  CHECK(tip->property("width").toDouble() ==
        token(harness, "toolTipMaxWidth").toDouble());
  CHECK(tip->property("height").toDouble() > 2.0 * line);
}

TEST_CASE("ToolTip sits centered above its parent", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, tool_tip_on_box));
  QObject* const tip = tool_tip(harness);
  REQUIRE(tip->setProperty("visible", true));
  REQUIRE(drive_until([tip] { return opened(*tip); }, 5s));
  const QQuickItem* const box = item_named(harness, "box");
  const QQuickItem* const popup = part(*tip, "contentItem")->parentItem();
  REQUIRE(popup != nullptr);
  const QPointF top_left = popup->mapToItem(box, QPointF{});
  CHECK(top_left.y() + popup->height() < 0.0);
  CHECK(std::abs(top_left.x() + popup->width() / 2 - box->width() / 2) < 1.0);
}

TEST_CASE("ToolTip takes its colors from Tokens, in both themes",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, tool_tip_on_box));
  const QObject* const tip = tool_tip(harness);
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*part(*tip, "background")) ==
          token_color(harness, "surfaceSolid"));
    CHECK(color_of(*part(*tip, "contentItem")) ==
          token_color(harness, "textPrimary"));
  }
}
