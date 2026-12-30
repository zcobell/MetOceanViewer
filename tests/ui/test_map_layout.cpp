// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// MapLayout (src/ui/qml/MapLayout.qml): the
// numbers of the map between the drawer and the Details card. That the map's
// controls stay, how tall the card is, where a toast is centered, and the part
// of the map left free. The real items by it: test_shell.cpp, and on a map
// test_map_keys.cpp and test_map_layers.cpp.

#include <QByteArray>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "map_beside_details.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

/// A MapLayout over a window the test sizes, laid out as the Shell's: the
/// top row down to 66, the drawer to 80 or 344, Details at (its width and 16 px
/// from the right, 74), the attribution's 32 px.
const QByteArray layout_in_window = R"(
import QtQuick
import MetOceanViewer
import MetOceanViewer.Design
Item {
    id: root
    property real windowWidth: 1280
    property real windowHeight: 800
    property bool drawerOpen: false
    property real drawerRight: root.drawerOpen ? 344 : 80
    property bool open: false
    property real asks: 0
    property MapLayout layout: MapLayout {
        windowWidth: root.windowWidth
        windowHeight: root.windowHeight
        topRowBottom: 66
        closedDrawerRight: 80
        drawerRight: root.drawerRight
        bottomInset: 32
        detailsOpen: root.open
        detailsX: root.windowWidth - Tokens.space4 - Tokens.detailsPanelWidth
        detailsY: 74
        detailsImplicitHeight: root.asks
    }
    function covers(x: real, y: real): bool {
        return root.layout.covers(Qt.point(x, y));
    }
}
)";

class LayoutRig {
 public:
  LayoutRig() : root_{&require_loaded(harness_.load_source(layout_in_window))} {
    layout_ = root_->property("layout").value<QObject*>();
    REQUIRE(layout_ != nullptr);
  }

  void set(const char* name, const QVariant& value) {
    REQUIRE(root_->setProperty(name, value));
  }
  void window(double width, double height) {
    set("windowWidth", width);
    set("windowHeight", height);
  }
  /// Opens Details at `height`.
  void open(double height) {
    set("asks", height);
    set("open", true);
  }
  [[nodiscard]] double number(const char* name) const {
    return layout_->property(name).toDouble();
  }
  [[nodiscard]] QRectF rect(const char* name) const {
    return layout_->property(name).toRectF();
  }
  [[nodiscard]] bool covers(double x, double y) const {
    bool covered = false;
    REQUIRE(QMetaObject::invokeMethod(root_, "covers",
                                      Q_RETURN_ARG(bool, covered),
                                      Q_ARG(double, x), Q_ARG(double, y)));
    return covered;
  }

 private:
  QuickHarness harness_;
  QObject* root_;
  QObject* layout_ = nullptr;
};

}  // namespace

// 16 px from the window's bottom, 42 px high, and 8 px of map
// between them and what ends above them.
TEST_CASE("The controls' place depends on the window's height alone",
          "[ui][map_layout]") {
  LayoutRig rig;
  for (const double height : {600.0, 627.0, 800.0, 1080.0}) {
    INFO("height " << height);
    rig.window(1280, height);
    for (const bool drawer : {false, true}) {
      rig.set("drawerOpen", drawer);
      rig.set("open", false);
      CHECK(rig.number("controlsTop") == height - 58);
      for (const double card : {short_card, one_pane_card, two_pane_card}) {
        rig.open(card);
        CHECK(rig.number("controlsTop") == height - 58);
        CHECK(rig.number("aboveControls") == height - 66);
      }
    }
  }
}

TEST_CASE("The card has the height it asks for, above the attribution",
          "[ui][map_layout]") {
  LayoutRig rig;
  rig.open(two_pane_card);
  // At 1280 x 800 both panes show whole.
  CHECK(rig.number("detailsHeight") == 663);
  // At the least window it ends 40 px above the bottom.
  rig.window(960, 600);
  CHECK(rig.number("detailsHeight") == 486);
  rig.set("asks", short_card);
  CHECK(rig.number("detailsHeight") == short_card);
}

TEST_CASE("A toast stands in the room that the drawer and Details leave",
          "[ui][map_layout]") {
  LayoutRig rig;
  struct Case {
    double width;
    bool drawer;
    bool details;
    double left;
    double right;
  };
  for (const Case& c : {
           // The window's middle, clear of the style menu.
           Case{.width = 1280,
                .drawer = false,
                .details = false,
                .left = 230,
                .right = 1050},
           Case{.width = 960,
                .drawer = false,
                .details = false,
                .left = 230,
                .right = 730},
           // Right of the open drawer, up to the window's margin.
           Case{.width = 1280,
                .drawer = true,
                .details = false,
                .left = 352,
                .right = 1264},
           Case{.width = 960,
                .drawer = true,
                .details = false,
                .left = 352,
                .right = 944},
           // Beside Details at 744, right of the drawer.
           Case{.width = 1280,
                .drawer = false,
                .details = true,
                .left = 88,
                .right = 736},
           Case{.width = 1280,
                .drawer = true,
                .details = true,
                .left = 352,
                .right = 736},
           // At 424 the open drawer leaves too little: over it.
           Case{.width = 960,
                .drawer = false,
                .details = true,
                .left = 88,
                .right = 416},
           Case{.width = 960,
                .drawer = true,
                .details = true,
                .left = 88,
                .right = 416},
       }) {
    INFO("width " << c.width << ", drawer " << c.drawer << ", details "
                  << c.details);
    rig.window(c.width, 800);
    rig.set("drawerOpen", c.drawer);
    rig.set("open", c.details);
    CHECK(rig.number("toastsCenter") == (c.left + c.right) / 2);
    CHECK(rig.number("toastsMaximumWidth") ==
          std::max(330.0, c.right - c.left));
  }
  // 330 px between the two are enough, 329 are not.
  rig.window(1280, 800);
  rig.set("open", true);
  rig.set("drawerRight", 744 - 16 - 330);
  CHECK(rig.number("toastsLeft") == 744 - 8 - 330);
  rig.set("drawerRight", 744 - 16 - 329);
  CHECK(rig.number("toastsLeft") == 88);
  // The same up to the window's edge: else in the window's middle.
  rig.set("open", false);
  rig.set("drawerRight", 1264 - 8 - 330);
  CHECK(rig.number("toastsLeft") == 1264 - 330);
  CHECK(rig.number("toastsRight") == 1264);
  rig.set("drawerRight", 1264 - 8 - 329);
  CHECK(rig.number("toastsLeft") == 230);
  CHECK(rig.number("toastsRight") == 1050);
}

TEST_CASE("The free map is what the drawer and the card leave",
          "[ui][map_layout]") {
  LayoutRig rig;
  rig.window(960, 600);
  // The same closed, open and tall: a flight's station opens Details.
  const QRectF free{80, 66, 344, 502};
  CHECK(rig.rect("freeMap") == free);
  CHECK(free.center() == QPointF{252, 317});
  rig.open(short_card);
  CHECK(rig.rect("freeMap") == free);
  rig.set("asks", two_pane_card);
  CHECK(rig.rect("freeMap") == free);
  CHECK(rig.rect("markRoom") == free.adjusted(24, 24, -24, -24));
  // The open drawer would leave 80 px: it does not count.
  rig.set("drawerOpen", true);
  CHECK(rig.rect("freeMap") == free);
  // Where it leaves enough, it does.
  rig.window(1280, 800);
  CHECK(rig.rect("freeMap") == QRectF{344, 66, 400, 702});
  // 120 px are enough, 119 are not.
  rig.set("drawerRight", 624);
  CHECK(rig.rect("freeMap").left() == 624);
  rig.set("drawerRight", 625);
  CHECK(rig.rect("freeMap").left() == 80);
}

TEST_CASE("What the card covers", "[ui][map_layout]") {
  LayoutRig rig;
  // Nothing while Details is closed.
  CHECK_FALSE(rig.covers(1000, 300));
  rig.open(short_card);  // to y 394
  CHECK(rig.covers(1000, 300));
  CHECK_FALSE(rig.covers(1000, 450));
  // Any of the mark: 24 px from the card's left edge at 744.
  CHECK(rig.covers(721, 300));
  CHECK_FALSE(rig.covers(720, 300));
  CHECK(rig.covers(1000, 417));
  CHECK_FALSE(rig.covers(1000, 418));
  // As the card grows.
  rig.set("asks", two_pane_card);
  CHECK(rig.covers(1000, 450));
}

// So the one pan that brings a station there is the last.
TEST_CASE("Details covers no station in the free map", "[ui][map_layout]") {
  LayoutRig rig;
  rig.open(two_pane_card + 1000);
  for (const bool drawer : {false, true}) {
    for (const QSizeF size : {QSizeF{1280, 800}, QSizeF{960, 600}}) {
      INFO("drawer " << drawer << ", window " << size.width());
      rig.set("drawerOpen", drawer);
      rig.window(size.width(), size.height());
      const QRectF room = rig.rect("markRoom");
      CHECK(rig.covers(room.right() + 1, room.bottom()));
      for (const QPointF& at : {room.topLeft(), room.topRight(),
                                room.bottomLeft(), room.bottomRight()}) {
        CHECK_FALSE(rig.covers(at.x(), at.y()));
      }
    }
  }
}
