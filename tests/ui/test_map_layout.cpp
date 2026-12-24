// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// MapLayout (src/ui/qml/MapLayout.qml; docs/chart-design.md §7.1): the
// numbers of the map beside the Details card. When the controls stand
// aside, that they move once, where the scale bar and then the controls
// hide, where a toast is centered, and the part of the map left free. The
// real items by it: test_shell.cpp, and on a map test_map_keys.cpp and
// test_map_layers.cpp.

#include <QByteArray>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "map_beside_details.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

/// A MapLayout over a window the test sizes, laid out as the Shell's: the
/// top row down to 66, the rail to 80, Details at (its width and 16 px from
/// the right, 74), the attribution's 32 px. `moves` counts how often the
/// controls went aside or back.
const QByteArray layout_in_window = R"(
import QtQuick
import MetOceanViewer
import MetOceanViewer.Design
Item {
    id: root
    property real windowWidth: 1280
    property real windowHeight: 800
    property bool panelOpen: false
    property real drawerRight: root.panelOpen ? 408 : 80
    property bool open: false
    property real asks: 0
    property bool toastShown: false
    property int moves: 0
    property MapLayout layout: MapLayout {
        windowWidth: root.windowWidth
        windowHeight: root.windowHeight
        topRowBottom: 66
        railRight: 80
        drawerRight: root.drawerRight
        bottomInset: 32
        detailsOpen: root.open
        detailsX: root.windowWidth - Tokens.space4 - Tokens.detailsPanelWidth
        detailsY: 74
        detailsImplicitHeight: root.asks
        toastShown: root.toastShown
        onControlsAsideChanged: root.moves += 1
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
  [[nodiscard]] bool flag(const char* name) const {
    return layout_->property(name).toBool();
  }
  [[nodiscard]] QRectF rect(const char* name) const {
    return layout_->property(name).toRectF();
  }
  [[nodiscard]] int moves() const { return root_->property("moves").toInt(); }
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

// §7.1's table: the least window whose controls can stay below the card.
TEST_CASE("The controls stand aside when the card needs their corner",
          "[ui][map_layout]") {
  LayoutRig rig;
  struct Case {
    double card;
    double least_window;
  };
  for (const Case& c : {Case{.card = one_pane_card, .least_window = 842},
                        Case{.card = two_pane_card, .least_window = 971}}) {
    INFO("card " << c.card);
    rig.open(c.card);
    rig.window(1280, c.least_window);
    CHECK_FALSE(rig.flag("controlsAside"));
    CHECK(rig.number("controlsLeft") == 1280 - 16 - 42);
    CHECK(rig.number("detailsHeight") == c.card);
    rig.window(1280, c.least_window - 1);
    CHECK(rig.flag("controlsAside"));
    CHECK(rig.number("controlsLeft") == 744 - 12 - 42);
    CHECK(rig.number("detailsHeight") == c.card);
    rig.set("open", false);
  }
}

TEST_CASE("The controls move once while Details is open", "[ui][map_layout]") {
  LayoutRig rig;
  // Loading: a short card.
  rig.open(short_card);
  CHECK(rig.moves() == 0);
  // The data, the residual's pane, that pane off and on, another station.
  for (const double height : {one_pane_card, two_pane_card, one_pane_card, two_pane_card, short_card,
                              one_pane_card, two_pane_card + 130}) {
    rig.set("asks", height);
    CHECK(rig.flag("controlsAside"));
  }
  CHECK(rig.moves() == 1);
  // The card itself keeps to what it asks for, and clear of the
  // attribution.
  rig.set("asks", short_card);
  CHECK(rig.number("detailsHeight") == short_card);
  CHECK(rig.number("neededHeight") == two_pane_card + 130);

  // Closed, they return; the next opening starts anew.
  rig.set("open", false);
  CHECK(rig.moves() == 2);
  CHECK(rig.number("neededHeight") == 0);
  rig.set("open", true);
  CHECK(rig.moves() == 2);
  CHECK_FALSE(rig.flag("controlsAside"));
}

TEST_CASE("Resizing the window moves the controls at one height",
          "[ui][map_layout]") {
  LayoutRig rig;
  rig.open(one_pane_card);
  REQUIRE(rig.flag("controlsAside"));
  REQUIRE(rig.moves() == 1);
  rig.window(1280, 1000);
  CHECK_FALSE(rig.flag("controlsAside"));
  rig.window(1280, 842);
  CHECK_FALSE(rig.flag("controlsAside"));
  rig.window(1280, 841);
  CHECK(rig.flag("controlsAside"));
  CHECK(rig.moves() == 3);
}

TEST_CASE("The smallest window: the card, the controls and the scale bar",
          "[ui][map_layout]") {
  LayoutRig rig;
  rig.window(960, 600);
  rig.open(two_pane_card);
  // As drawn: the card is 486 px and ends 40 px above the bottom.
  CHECK(rig.number("detailsHeight") == 486);
  CHECK(rig.flag("controlsAside"));
  CHECK(rig.flag("controlsFit"));
  CHECK(rig.flag("scaleBarFits"));
  CHECK(rig.number("controlsLeft") == 370);
  CHECK(rig.number("detailsGroupLeft") == 370 - 12 - 152);
  // With the side panel open, 16 px are left: neither shows.
  rig.set("panelOpen", true);
  CHECK_FALSE(rig.flag("controlsFit"));
  CHECK_FALSE(rig.flag("scaleBarFits"));
  CHECK(rig.number("detailsGroupLeft") == 424);
  // Until Details closes.
  rig.set("open", false);
  CHECK(rig.flag("controlsFit"));
  CHECK(rig.flag("scaleBarFits"));
}

TEST_CASE("Beside the card the scale bar hides first, then the controls",
          "[ui][map_layout]") {
  LayoutRig rig;
  rig.open(two_pane_card);
  const double card = 744;
  struct Case {
    double room;
    bool bar;
    bool controls;
  };
  for (const Case& c : {Case{.room = 230, .bar = true, .controls = true},
                        Case{.room = 229, .bar = false, .controls = true},
                        Case{.room = 66, .bar = false, .controls = true},
                        Case{.room = 65, .bar = false, .controls = false}}) {
    INFO("room " << c.room);
    rig.set("drawerRight", card - c.room);
    CHECK(rig.flag("scaleBarFits") == c.bar);
    CHECK(rig.flag("controlsFit") == c.controls);
  }
}

TEST_CASE("A toast stands in the room beside the controls aside",
          "[ui][map_layout]") {
  LayoutRig rig;
  // In the corner: centered in the window, clear of the corner both sides.
  CHECK(rig.number("toastsCenter") == 640);
  CHECK(rig.number("toastsMaximumWidth") == 1280 - 2 * 230);
  rig.open(two_pane_card);
  // Right of the rail, left of the controls at 690.
  CHECK(rig.flag("toastsAside"));
  CHECK(rig.number("toastsCenter") == (92 + 678) / 2.0);
  CHECK(rig.number("toastsMaximumWidth") == 678 - 92);
  // The open panel leaves too little: over the panel.
  rig.set("panelOpen", true);
  CHECK(rig.number("toastsCenter") == (16 + 678) / 2.0);
  CHECK(rig.number("toastsMaximumWidth") == 678 - 16);

  // The scale bar aside gives it its place; in the corner both show.
  rig.set("panelOpen", false);
  CHECK(rig.flag("scaleBarHasPlace"));
  rig.set("toastShown", true);
  CHECK_FALSE(rig.flag("scaleBarHasPlace"));
  // Its place is still kept clear: a toast moves nothing else.
  CHECK(rig.number("detailsGroupLeft") == 690 - 12 - 152);
  rig.set("open", false);
  CHECK(rig.flag("scaleBarHasPlace"));
  rig.set("open", true);

  // The smallest window, and with the controls hidden there.
  rig.window(960, 600);
  CHECK(rig.number("toastsCenter") == (16 + 358) / 2.0);
  CHECK(rig.number("toastsMaximumWidth") == 342);
  rig.set("panelOpen", true);
  CHECK_FALSE(rig.flag("toastsAside"));
  CHECK(rig.number("toastsCenter") == 480);
}

TEST_CASE("The free map is what the card and the controls' place leave",
          "[ui][map_layout]") {
  LayoutRig rig;
  rig.window(960, 600);
  // The same closed, open and tall: a flight's station opens Details.
  const QRectF free{80, 66, 290, 502};
  CHECK(rig.rect("freeMap") == free);
  CHECK(free.center() == QPointF{225, 317});
  rig.open(short_card);
  CHECK(rig.rect("freeMap") == free);
  rig.set("asks", two_pane_card);
  CHECK(rig.rect("freeMap") == free);
  CHECK(rig.rect("markRoom") == free.adjusted(16, 16, -16, -16));
  // The open panel would leave nothing: it does not count.
  rig.set("panelOpen", true);
  CHECK(rig.rect("freeMap") == free);
  // Where it leaves enough, it does.
  rig.window(1280, 800);
  CHECK(rig.rect("freeMap") == QRectF{408, 66, 282, 702});
  // 120 px are enough, 119 are not.
  rig.set("drawerRight", 570);
  CHECK(rig.rect("freeMap").left() == 570);
  rig.set("drawerRight", 571);
  CHECK(rig.rect("freeMap").left() == 80);
}

TEST_CASE("What the card and the controls' place cover", "[ui][map_layout]") {
  LayoutRig rig;
  // Nothing while Details is closed.
  CHECK_FALSE(rig.covers(1000, 300));
  rig.open(short_card);  // to y 394
  CHECK(rig.covers(1000, 300));
  CHECK_FALSE(rig.covers(1000, 450));
  // Any of the mark: 16 px from the card's left edge at 744.
  CHECK(rig.covers(729, 300));
  CHECK_FALSE(rig.covers(728, 300));
  CHECK(rig.covers(1000, 409));
  CHECK_FALSE(rig.covers(1000, 410));
  // The controls' place aside, from 690, before they are there.
  REQUIRE_FALSE(rig.flag("controlsAside"));
  CHECK(rig.covers(700, 700));
  CHECK(rig.covers(675, 700));
  CHECK_FALSE(rig.covers(674, 700));
  CHECK_FALSE(rig.covers(700, 500));
  // As the card grows.
  rig.set("asks", two_pane_card);
  CHECK(rig.covers(1000, 450));
}

// So the one pan that brings a station there is the last.
TEST_CASE("Nothing covers a station in the free map", "[ui][map_layout]") {
  LayoutRig rig;
  rig.open(two_pane_card + 1000);
  for (const bool panel : {false, true}) {
    for (const QSizeF size : {QSizeF{1280, 800}, QSizeF{960, 600}}) {
      INFO("panel " << panel << ", window " << size.width());
      rig.set("panelOpen", panel);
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
