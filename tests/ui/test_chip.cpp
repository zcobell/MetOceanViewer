// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house Chip (src/ui/qml/design/Chip.qml; docs/gui-design.md §6.4):
// the checklist; a check box to screen readers when checkable, a button
// when not.

#include <QColor>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

const QByteArray two_chips = R"(
  Chip {
    objectName: "first"
    checkable: true
    checked: true
    text: "CO-OPS"
    onClicked: parent.clicks += 1
  }
  Chip {
    objectName: "second"
    x: 200
    text: "Clear filters"
  }
)";

}  // namespace

TEST_CASE("Chip is a check box when checkable, a button when not",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_chips));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  CheckBox \"CO-OPS\" checked\n"
        "  Button \"Clear filters\"\n");
}

TEST_CASE("Tab reaches Chips in reading order, the ring on keyboard focus",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_chips));
  check_tab_order_and_ring(harness, *item_named(harness, "first"),
                           *item_named(harness, "second"));
}

TEST_CASE("Space and Enter press a Chip, flipping a checkable one",
          "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_controls(harness, two_chips);
  const QQuickItem* const first = item_named(harness, "first");
  tab(harness);
  REQUIRE(first->hasActiveFocus());
  press_space_and_enter(harness, *root);
  // Checked, then unchecked, checked and unchecked.
  CHECK_FALSE(first->property("checked").toBool());
}

TEST_CASE("A Chip shows hover and press in its text's color",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_chips));
  QQuickItem* const first = item_named(harness, "first");
  const QQuickItem* const label = text_item(*first, QStringLiteral("CO-OPS"));
  const auto* const layer =
      first->findChild<QQuickItem*>(QStringLiteral("stateLayer"));
  REQUIRE(layer != nullptr);
  for (const bool checked : {true, false}) {
    INFO("checked " << checked);
    REQUIRE(first->setProperty("checked", checked));
    CHECK(color_of(*layer) == color_of(*label));
  }
  check_state_layer(harness, *first);
}

TEST_CASE("A Chip is filled when checked, outlined when not, in both themes",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_chips));
  QQuickItem* const first = item_named(harness, "first");
  const QQuickItem* const pill = part(*first, "background");
  const QQuickItem* const label = text_item(*first, QStringLiteral("CO-OPS"));
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    REQUIRE(first->setProperty("checked", true));
    CHECK(color_of(*pill) == token_color(harness, "surfaceSunken"));
    CHECK(color_of(*label) == token_color(harness, "textPrimary"));
    REQUIRE(first->setProperty("checked", false));
    CHECK(color_of(*pill).alpha() == 0);
    CHECK(border_of(*pill)->property("color") ==
          token_color(harness, "outlineControl"));
    CHECK(color_of(*label) == token_color(harness, "textSecondary"));
  }
  // Not checkable: always filled.
  const QQuickItem* const second = item_named(harness, "second");
  CHECK(color_of(*part(*second, "background")) ==
        token_color(harness, "surfaceSunken"));
}

TEST_CASE("An unchecked Chip's outline thickens in high contrast",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_chips));
  check_outline_thickens(harness,
                         *part(*item_named(harness, "first"), "background"));
}

TEST_CASE("A disabled Chip is skipped and ignores clicks", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_chips));
  check_disabled_is_skipped(harness, *item_named(harness, "first"),
                            *item_named(harness, "second"));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  CheckBox \"CO-OPS\" checked disabled\n"
        "  Button \"Clear filters\" focused\n");
}

TEST_CASE("Chip stands out from a sunken surface where it is on one",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  Chip {
    objectName: "onCard"
    text: "CO-OPS"
  }
  Chip {
    objectName: "onSunken"
    x: 200
    text: "Fine mesh"
    onSunken: true
  }
)"));
  const auto fill = [&harness](const char* name) {
    return part(*item_named(harness, name), "background")
        ->property("color")
        .value<QColor>();
  };
  CHECK(fill("onCard") == token(harness, "surfaceSunken").value<QColor>());
  CHECK(fill("onSunken") == token(harness, "surfaceSolid").value<QColor>());
}

TEST_CASE("Chip is a chip's height and a large enough target",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_chips));
  const QQuickItem* const first = item_named(harness, "first");
  CHECK(first->height() == token(harness, "chipHeight").toDouble());
  check_target_size(*first);
}
