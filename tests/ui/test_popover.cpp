// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house Popover (src/ui/qml/design/Popover.qml; docs/gui-design.md
// §6.4): opened by a control beside it, drawn inside the window, closed by
// Escape, by a press outside and by dismiss(), and the focus after each. Its
// surface takes the wheel over its padding too, so what lies under it (the
// map) does not scroll.

#include <QByteArray>
#include <QCoreApplication>
#include <QMetaObject>
#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QWheelEvent>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

/// A field that opens a popover of one button, over an area that counts
/// the wheel in `clicks`; then a button.
const QByteArray field_with_popover = R"(
  WheelHandler {
    onWheel: parent.clicks += 1
  }
  FieldButton {
    id: field
    objectName: "field"
    width: 160
    label: "Range"
    text: "Last 24 hours"
    onOpenRequested: popover.open()
    Popover {
      id: popover
      objectName: "popover"
      y: field.height
      contentItem: Item {
        implicitWidth: 200
        implicitHeight: 80
        Button {
          objectName: "inside"
          text: "Fetch"
        }
      }
      onOpened: contentItem.children[0].forceActiveFocus(Qt.PopupFocusReason)
    }
  }
  Button {
    objectName: "after"
    x: 260
    text: "Apply"
  }
)";

struct Rig {
  Rig() { static_cast<void>(load_controls(harness, field_with_popover)); }

  [[nodiscard]] QQuickItem* field() const {
    return item_named(harness, "field");
  }
  [[nodiscard]] QObject* popover() const {
    auto* const found = field()->findChild<QObject*>(QStringLiteral("popover"));
    REQUIRE(found != nullptr);
    return found;
  }
  [[nodiscard]] QQuickItem* background() const {
    auto* const item = qobject_cast<QQuickItem*>(
        popover()->property("background").value<QObject*>());
    REQUIRE(item != nullptr);
    return item;
  }
  /// One notch of the wheel at `where` in the window.
  void wheel_at(QPointF where) const {
    QQuickWindow* const window = field()->window();
    constexpr int notch = 120;
    QWheelEvent event{where,
                      window->mapToGlobal(where),
                      QPoint{},
                      QPoint{0, notch},
                      Qt::NoButton,
                      Qt::NoModifier,
                      Qt::NoScrollPhase,
                      false};
    QCoreApplication::sendEvent(window, &event);
  }

  QuickHarness harness;
};

}  // namespace

TEST_CASE("Escape closes a Popover, the focus back as it came",
          "[ui][controls]") {
  Rig rig;
  SECTION("opened from the keyboard: the ring shows") {
    open_from_keyboard(rig.harness, *rig.field(), *rig.popover());
    check_drawn_in_window(rig.harness, *rig.popover());
    CHECK(item_named(rig.harness, "inside")->hasActiveFocus());
    rig.harness.press_key(Qt::Key_Escape);
    REQUIRE(wait_until_closed(*rig.popover()));
    CHECK(rig.field()->hasActiveFocus());
    CHECK(focus_ring_shown(*rig.field()));
  }
  SECTION("opened by a click: it does not") {
    rig.harness.click(*rig.field());
    REQUIRE(wait_until_opened(*rig.popover()));
    rig.harness.press_key(Qt::Key_Escape);
    REQUIRE(wait_until_closed(*rig.popover()));
    CHECK(rig.field()->hasActiveFocus());
    CHECK_FALSE(focus_ring_shown(*rig.field()));
  }
}

TEST_CASE("dismiss() gives the focus back only when the Popover has it",
          "[ui][controls]") {
  Rig rig;
  open_from_keyboard(rig.harness, *rig.field(), *rig.popover());
  SECTION("it has it") {
    REQUIRE(QMetaObject::invokeMethod(rig.popover(), "dismiss"));
    REQUIRE(wait_until_closed(*rig.popover()));
    CHECK(rig.field()->hasActiveFocus());
  }
  SECTION("the user went elsewhere") {
    QQuickItem* const after = item_named(rig.harness, "after");
    after->forceActiveFocus(Qt::OtherFocusReason);
    REQUIRE(after->hasActiveFocus());
    REQUIRE(QMetaObject::invokeMethod(rig.popover(), "dismiss"));
    REQUIRE(wait_until_closed(*rig.popover()));
    CHECK(after->hasActiveFocus());
  }
}

TEST_CASE("A Popover takes the wheel over its padding", "[ui][controls]") {
  Rig rig;
  rig.harness.click(*rig.field());
  REQUIRE(wait_until_opened(*rig.popover()));
  const QQuickItem* const surface = rig.background();
  // Two pixels in: the padding, where no content is.
  rig.wheel_at(surface->mapToScene(
      QPointF{surface->width() - 2, surface->height() - 2}));
  CHECK(clicks(rig.harness.root()) == 0);
  // Beside it, the wheel is the page's.
  rig.wheel_at(surface->mapToScene(
      QPointF{surface->width() + 40, surface->height() + 10}));
  CHECK(clicks(rig.harness.root()) == 1);
}
