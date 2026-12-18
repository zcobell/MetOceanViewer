// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house Button (src/ui/qml/design/Button.qml; docs/gui-design.md
// §6.4): the checklist, and its four variants' colors in both themes.

#include <QObject>
#include <QQuickItem>
#include <QString>
#include <array>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

// Two buttons in reading order, each counting its clicks on the root.
const QByteArray two_buttons = R"(
  Button {
    objectName: "first"
    text: "Save"
    onClicked: parent.clicks += 1
  }
  Button {
    objectName: "second"
    x: 200
    text: "Cancel"
  }
)";

}  // namespace

TEST_CASE("Button is a Templates button named by its text", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_buttons));
  const QQuickItem* const first = item_named(harness, "first");
  CHECK(first->inherits("QQuickButton"));
  // Its label and icon are no nodes of their own.
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Button \"Save\"\n"
        "  Button \"Cancel\"\n");
}

TEST_CASE("Tab reaches Buttons in reading order, the ring on keyboard focus",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_buttons));
  check_tab_order_and_ring(harness, *item_named(harness, "first"),
                           *item_named(harness, "second"));
}

TEST_CASE("Space and Enter press a Button", "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_controls(harness, two_buttons);
  tab(harness);
  REQUIRE(item_named(harness, "first")->hasActiveFocus());
  press_space_and_enter(harness);
  CHECK(clicks(*root) == 3);
  harness.click(*item_named(harness, "first"));
  CHECK(clicks(*root) == 4);
}

TEST_CASE("A disabled Button is skipped, ignores clicks and says so",
          "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_controls(harness, two_buttons);
  QQuickItem* const first = item_named(harness, "first");
  first->setEnabled(false);
  tab(harness);
  CHECK(item_named(harness, "second")->hasActiveFocus());
  harness.click(*first);
  CHECK(clicks(*root) == 0);
  CHECK(first->opacity() == token(harness, "disabledOpacity").toDouble());
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Button \"Save\" disabled\n"
        "  Button \"Cancel\" focused\n");
}

TEST_CASE("Button is a control's height and a large enough target",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, two_buttons));
  const QQuickItem* const first = item_named(harness, "first");
  CHECK(first->height() == token(harness, "controlHeight").toDouble());
  check_target_size(*first);
}

TEST_CASE("Button variants take their colors from Tokens, in both themes",
          "[ui][controls]") {
  struct Variant {
    const char* name;
    const char* fill;
    const char* foreground;
  };
  // Secondary is the default.
  constexpr std::array variants{
      Variant{.name = "", .fill = "accentSoft", .foreground = "textAccent"},
      Variant{.name = "Button.Primary",
              .fill = "accent",
              .foreground = "textOnAccent"},
      Variant{.name = "Button.Secondary",
              .fill = "accentSoft",
              .foreground = "textAccent"},
      Variant{.name = "Button.Danger",
              .fill = "dangerSoft",
              .foreground = "danger"},
      Variant{.name = "Button.Quiet",
              .fill = "surfaceSunken",
              .foreground = "textPrimary"},
  };
  for (const Variant& variant : variants) {
    INFO("variant " << (variant.name[0] == '\0' ? "(default)" : variant.name));
    QuickHarness harness;
    const QByteArray assignment = variant.name[0] == '\0'
                                      ? QByteArray{}
                                      : QByteArray{"variant: "} + variant.name;
    static_cast<void>(
        load_controls(harness,
                      "Button { objectName: \"button\"; text: \"Go\"; glyph: "
                      "Icons.add; " +
                          assignment + " }"));
    const QQuickItem* const button = item_named(harness, "button");
    for (const bool dark : {false, true}) {
      INFO((dark ? "dark" : "light"));
      set_token_input(harness, "dark", dark);
      CHECK(color_of(*part(*button, "background")) ==
            token_color(harness, variant.fill));
      CHECK(color_of(*text_item(*button, QStringLiteral("Go"))) ==
            token_color(harness, variant.foreground));
      CHECK(color_of(*text_item(*button, icon_glyph(harness, "add"))) ==
            token_color(harness, variant.foreground));
    }
  }
}

TEST_CASE("Button shows its glyph before its text, and none without one",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, R"(
  Button { objectName: "plain"; text: "Save" }
  Button { objectName: "withIcon"; x: 200; text: "Add"; glyph: Icons.add }
)"));
  const QQuickItem* const icon =
      text_item(*item_named(harness, "withIcon"), icon_glyph(harness, "add"));
  const QQuickItem* const label =
      text_item(*item_named(harness, "withIcon"), QStringLiteral("Add"));
  CHECK(icon->isVisible());
  CHECK(icon->mapToScene({}).x() < label->mapToScene({}).x());
  // The plain button's Icon shows the empty glyph: hidden.
  const QQuickItem* const empty =
      text_item(*item_named(harness, "plain"), QString{});
  CHECK_FALSE(empty->isVisible());
}
