// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The drawer's button (src/ui/qml/DataButton.qml; docs/gui-design.md §6.6,
// decision 164) alone: an icon over its caption, or the panel's header, one
// button in both, with the count of project layers. What it opens is in
// test_shell.cpp, its way between the two in test_motion.cpp.

#include <QByteArray>
#include <QObject>
#include <QQuickItem>
#include <QSizeF>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

/// The button, whose clicks open and close nothing but `open`, then another.
const QByteArray button_in_window = R"(
import QtQuick
import MetOceanViewer
import MetOceanViewer.Design
Item {
    id: root
    property int clicks: 0
    property bool open: false
    property int projects: 0
    width: 400
    height: 200
    DataButton {
        objectName: "dataButton"
        motion: DrawerMotion { open: root.open }
        projects: root.projects
        onClicked: root.clicks += 1
    }
    Button {
        objectName: "after"
        y: 100
        text: "After"
    }
}
)";

struct ButtonRig {
  ButtonRig() {
    static_cast<void>(require_loaded(harness.load_source(button_in_window)));
    REQUIRE(harness.show());
  }
  void set(const char* name, const QVariant& value) {
    REQUIRE(harness.root().setProperty(name, value));
  }

  QuickHarness harness;
  QQuickItem* button = item_named(harness, "dataButton");
};

}  // namespace

TEST_CASE("The Data button is a button by the checklist, open and closed",
          "[ui][data_button]") {
  for (const bool open : {false, true}) {
    INFO((open ? "open" : "closed"));
    ButtonRig rig;
    rig.set("open", open);
    check_target_size(*rig.button);
    CHECK(rig.harness.accessibility_tree().toStdString() ==
          "Window \"\"\n"
          "  Button \"Data\"\n"
          "  Button \"After\"\n");
    check_tab_order_and_ring(rig.harness, *rig.button,
                             *item_named(rig.harness, "after"));
    rig.button->forceActiveFocus(Qt::TabFocusReason);
    press_space_and_enter(rig.harness, rig.harness.root());
    CHECK(rig.button->hasActiveFocus());
    check_state_layer(rig.harness, *rig.button);
  }
}

TEST_CASE("A key held down presses the Data button once", "[ui][data_button]") {
  ButtonRig rig;
  rig.button->forceActiveFocus(Qt::TabFocusReason);
  for (const ActivationKey& key : activation_keys) {
    INFO("key " << key.name);
    const int before = clicks(rig.harness.root());
    rig.harness.hold_key(key.key, key.modifiers, QString::fromLatin1(key.text),
                         3);
    CHECK(clicks(rig.harness.root()) == before + 1);
  }
}

TEST_CASE("The Data button is an icon over a caption, then a title beside it",
          "[ui][data_button]") {
  ButtonRig rig;
  QuickHarness& harness = rig.harness;
  const QQuickItem* const icon = icon_of(harness, *rig.button, "database");
  const QQuickItem* const caption = item_named(harness, "dataCaption");
  const QQuickItem* const title = item_named(harness, "panelTitle");
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    rig.set("open", false);
    CHECK(rig.button->size() ==
          QSizeF{token(harness, "dataButtonWidth").toDouble(),
                 token(harness, "dataButtonHeight").toDouble()});
    CHECK(caption->isVisible());
    CHECK_FALSE(title->isVisible());
    CHECK_FALSE(icon->property("filled").toBool());
    CHECK(color_of(*icon) == token_color(harness, "textSecondary"));

    rig.set("open", true);
    CHECK(rig.button->height() == token(harness, "controlHeight").toDouble());
    CHECK_FALSE(caption->isVisible());
    CHECK(title->isVisible());
    CHECK(icon->property("filled").toBool());
    CHECK(color_of(*icon) == token_color(harness, "textAccent"));
    CHECK(color_of(*title) == token_color(harness, "textPrimary"));
  }
}

TEST_CASE("The Data button counts the project layers, open and closed",
          "[ui][data_button]") {
  ButtonRig rig;
  const QQuickItem* const badge = item_in(*rig.button, "badge");
  CHECK_FALSE(badge->isVisible());
  CHECK(accessible_description(*rig.button) == QStringLiteral("collapsed"));
  rig.set("projects", 1);
  CHECK(badge->isVisible());
  CHECK(accessible_description(*rig.button) ==
        QStringLiteral("collapsed, 1 project layer"));
  rig.set("projects", 12);
  rig.set("open", true);
  CHECK(badge->isVisible());
  CHECK(text_item(*badge, QStringLiteral("12"))->isVisible());
  CHECK(accessible_description(*rig.button) ==
        QStringLiteral("expanded, 12 project layers"));
}
