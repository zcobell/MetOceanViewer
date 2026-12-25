// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house ModalHost (src/ui/qml/design/ModalHost.qml; docs/gui-design.md
// §6.4, §1.3): an in-window Dialog over the scrim that keeps Tab inside,
// closes on Escape and gives the focus back to its opener.

#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>

#include "control_checklist.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

// An opener, a button beneath the host, and the host with two buttons of
// its own; Done closes it, Drop destroys the opener.
const QByteArray modal_host = R"(
  Button {
    id: opener
    objectName: "opener"
    text: "Open"
    onClicked: host.open()
  }
  Button {
    objectName: "beneath"
    x: 300
    y: 160
    text: "Beneath"
    onClicked: parent.clicks += 1
  }
  ModalHost {
    id: host
    objectName: "host"
    title: "Chart"
    Row {
      Button {
        objectName: "done"
        text: "Done"
        onClicked: host.close()
      }
      Button {
        objectName: "drop"
        text: "Drop"
        onClicked: opener.destroy()
      }
    }
  }
)";

/// The host, opened from the keyboard by its opener.
QObject* open_host_from_keyboard(QuickHarness& harness) {
  QObject* const host = popup_named(harness, "host");
  open_from_keyboard(harness, *item_named(harness, "opener"), *host);
  return host;
}

}  // namespace

TEST_CASE("ModalHost is an in-window Dialog named by its title",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, modal_host));
  check_drawn_in_window(harness, *open_host_from_keyboard(harness));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Button \"Open\"\n"
        "  Button \"Beneath\"\n"
        "  Dialog \"Chart\" focused\n"
        "    Button \"Done\"\n"
        "    Button \"Drop\"\n");
}

TEST_CASE("ModalHost needs a title", "[ui][controls]") {
  check_requires("ModalHost {}", "title");
}

TEST_CASE("Tab and Shift Tab stay inside an open ModalHost", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, modal_host));
  static_cast<void>(open_host_from_keyboard(harness));
  const QQuickItem* const done = item_named(harness, "done");
  const QQuickItem* const drop = item_named(harness, "drop");
  tab(harness);
  CHECK(done->hasActiveFocus());
  CHECK(focus_ring_shown(*done));
  tab(harness);
  CHECK(drop->hasActiveFocus());
  tab(harness);
  CHECK(done->hasActiveFocus());
  backtab(harness);
  CHECK(drop->hasActiveFocus());
  backtab(harness);
  CHECK(done->hasActiveFocus());
}

TEST_CASE(
    "Escape closes a ModalHost and gives the focus back to its opener, "
    "ring and all",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, modal_host));
  const QObject* const host = open_host_from_keyboard(harness);
  const QQuickItem* const opener = item_named(harness, "opener");
  CHECK_FALSE(opener->hasActiveFocus());
  tab(harness);  // into the host: Escape reaches it from a child too
  harness.press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(*host));
  CHECK(opener->hasActiveFocus());
  CHECK(focus_ring_shown(*opener));
}

TEST_CASE("A ModalHost opened by a click gives the focus back with no ring",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, modal_host));
  QObject* const host = popup_named(harness, "host");
  const QQuickItem* const opener = item_named(harness, "opener");
  harness.click(*opener);
  REQUIRE(wait_until_opened(*host));
  harness.click(*item_named(harness, "done"));
  REQUIRE(wait_until_closed(*host));
  CHECK(opener->hasActiveFocus());
  CHECK_FALSE(focus_ring_shown(*opener));
}

TEST_CASE("A ModalHost whose opener is gone closes quietly", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, modal_host));
  const QObject* const host = open_host_from_keyboard(harness);
  harness.click(*item_named(harness, "drop"));
  REQUIRE(drive_until(
      [&harness] { return harness.find(QStringLiteral("opener")) == nullptr; },
      std::chrono::seconds{5}));
  // Quietly: focusing a destroyed opener would be a QML warning, which
  // fails the test (QuickHarness).
  harness.press_key(Qt::Key_Escape);
  CHECK(wait_until_closed(*host));
}

TEST_CASE("A ModalHost whose opener was hidden gives the focus elsewhere",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, modal_host));
  QObject* const host = popup_named(harness, "host");
  QQuickItem* const beneath = item_named(harness, "beneath");
  REQUIRE(host->setProperty("focusFallback", QVariant::fromValue(beneath)));
  static_cast<void>(open_host_from_keyboard(harness));
  item_named(harness, "opener")->setVisible(false);
  harness.press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(*host));
  CHECK(beneath->hasActiveFocus());
}

TEST_CASE("The scrim takes clicks without closing the ModalHost",
          "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_controls(harness, modal_host);
  const QObject* const host = open_host_from_keyboard(harness);
  harness.click(*item_named(harness, "beneath"));
  CHECK(clicks(*root) == 0);
  CHECK(is_open(*host));
  // Closed, the button beneath takes clicks again.
  harness.press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(*host));
  harness.click(*item_named(harness, "beneath"));
  CHECK(clicks(*root) == 1);
}

TEST_CASE("ModalHost takes its scrim and surface from Tokens, in both themes",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, modal_host));
  const QObject* const host = open_host_from_keyboard(harness);
  const QQuickItem* const scrim = item_named(harness, "scrim");
  const QQuickItem* const face = face_of(*host);
  CHECK(face->property("radius").toInt() ==
        token(harness, "radiusLarge").toInt());
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*scrim) == token_color(harness, "scrim"));
    CHECK(color_of(*face) == token_color(harness, "surfaceSolid"));
    CHECK(border_of(*face)->property("color") ==
          token_color(harness, "outline"));
  }
}

TEST_CASE("ModalHost's outline thickens in high contrast", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, modal_host));
  check_outline_thickens(harness, *face_of(*open_host_from_keyboard(harness)));
}
