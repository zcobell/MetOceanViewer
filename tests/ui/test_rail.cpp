// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house Rail and RailTab (src/ui/qml/design/Rail.qml, RailTab.qml;
// docs/gui-design.md §6.4): the checklist for a composite, the tabs
// stacked down the rail, the current one in the accent, and the badge.
// SegmentedControl's test covers the ChoiceBar mechanics they share
// (activated, a binding on currentIndex, focus before the index).

#include <QList>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

// Two tabs, the first current, counting the user's choices on the root,
// then a button.
const QByteArray rail_then_button = R"(
  Rail {
    objectName: "rail"
    Accessible.name: "Panels"
    onActivated: parent.clicks += 1
    RailTab { glyph: Icons.database; text: "Data"; badge: 3 }
    RailTab { glyph: Icons.tune; text: "Query" }
  }
  Button {
    objectName: "after"
    x: 200
    text: "Apply"
  }
)";

QObject* rail(const QuickHarness& harness) {
  return item_named(harness, "rail");
}

QList<QQuickItem*> tabs(const QuickHarness& harness) {
  QList<QQuickItem*> found = container_items(*rail(harness));
  REQUIRE(found.size() == 2);
  return found;
}

QQuickItem* badge(const QQuickItem& tab) {
  auto* const found = tab.findChild<QQuickItem*>(QStringLiteral("badge"));
  REQUIRE(found != nullptr);
  return found;
}

}  // namespace

TEST_CASE("Rail is a named page tab list, the current tab selected",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, rail_then_button));
  // The icons, labels and badge are no nodes of their own.
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  PageTabList \"Panels\"\n"
        "    PageTab \"Data\" checked selected\n"
        "    PageTab \"Query\"\n"
        "  Button \"Apply\"\n");
}

TEST_CASE("Rail is one tab stop; Down and Up move within it",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, rail_then_button));
  check_one_tab_stop_with_arrows(harness, *rail(harness), tabs(harness),
                                 *item_named(harness, "after"), Qt::Key_Down,
                                 Qt::Key_Up);
}

TEST_CASE("Space, Enter and a click choose a RailTab", "[ui][controls]") {
  QuickHarness harness;
  const QObject* const root = load_controls(harness, rail_then_button);
  tab(harness);
  press_space_and_enter(harness, *root);
  harness.click(*tabs(harness)[1]);
  CHECK(clicks(*root) == 4);
  CHECK(rail(harness)->property("currentIndex").toInt() == 1);
  // The rail is a focus scope: focused while one of its tabs is.
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  PageTabList \"Panels\" focused\n"
        "    PageTab \"Data\"\n"
        "    PageTab \"Query\" focused checked selected\n"
        "  Button \"Apply\"\n");
}

TEST_CASE("A RailTab needs a glyph and a text", "[ui][controls]") {
  SECTION("no text") {
    QuickHarness harness;
    const auto loaded = harness.load_source(
        "import QtQuick\nimport MetOceanViewer.Design\n"
        "Rail { RailTab { glyph: Icons.tune } }\n");
    REQUIRE_FALSE(loaded.has_value());
    CHECK(loaded.error().contains(QStringLiteral("text")));
  }
  SECTION("no glyph") {
    QuickHarness harness;
    const auto loaded = harness.load_source(
        "import QtQuick\nimport MetOceanViewer.Design\n"
        "Rail { RailTab { text: \"Query\" } }\n");
    REQUIRE_FALSE(loaded.has_value());
    CHECK(loaded.error().contains(QStringLiteral("glyph")));
  }
}

TEST_CASE("A RailTab shows hover and press in its icon's color",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, rail_then_button));
  check_state_layer(harness, *tabs(harness)[1]);
}

TEST_CASE(
    "The current RailTab takes the accent and a filled icon, in both themes",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, rail_then_button));
  const QList<QQuickItem*> all = tabs(harness);
  const QQuickItem* const data_icon = icon_of(harness, *all[0], "database");
  const QQuickItem* const query_icon = icon_of(harness, *all[1], "tune");
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*part(*all[0], "background")) ==
          token_color(harness, "accentSoft"));
    CHECK(color_of(*data_icon) == token_color(harness, "textAccent"));
    CHECK(color_of(*text_item(*all[0], QStringLiteral("Data"))) ==
          token_color(harness, "textAccent"));
    CHECK(color_of(*part(*all[1], "background")).alpha() == 0);
    CHECK(color_of(*query_icon) == token_color(harness, "textSecondary"));
    CHECK(color_of(*text_item(*all[1], QStringLiteral("Query"))) ==
          token_color(harness, "textSecondary"));
  }
  CHECK(data_icon->property("filled").toBool());
  CHECK_FALSE(query_icon->property("filled").toBool());
}

TEST_CASE("A RailTab's badge shows its count, and nothing at 0",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, rail_then_button));
  const QList<QQuickItem*> all = tabs(harness);
  QQuickItem* const shown = badge(*all[0]);
  CHECK(shown->isVisible());
  CHECK(text_item(*shown, QStringLiteral("3"))->isVisible());
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(*shown) == token_color(harness, "accent"));
    CHECK(color_of(*text_item(*shown, QStringLiteral("3"))) ==
          token_color(harness, "textOnAccent"));
  }
  CHECK_FALSE(badge(*all[1])->isVisible());
  REQUIRE(all[0]->setProperty("badge", 0));
  CHECK_FALSE(shown->isVisible());
}

TEST_CASE("A disabled Rail is skipped and ignores clicks", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, rail_then_button));
  check_disabled_is_skipped(harness, *item_named(harness, "rail"),
                            *item_named(harness, "after"));
}

TEST_CASE("Rail stacks its tabs, each a rail tab's size", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, rail_then_button));
  const QList<QQuickItem*> all = tabs(harness);
  for (const QQuickItem* const railTab : all) {
    CHECK(railTab->width() == token(harness, "railTabWidth").toDouble());
    CHECK(railTab->height() == token(harness, "railTabHeight").toDouble());
    check_target_size(*railTab);
  }
  const double gap = token(harness, "space1").toDouble();
  CHECK(all[0]->mapToScene({}).x() == all[1]->mapToScene({}).x());
  CHECK(all[1]->mapToScene({}).y() ==
        all[0]->mapToScene({}).y() + all[0]->height() + gap);
  const QQuickItem* const group = item_named(harness, "rail");
  CHECK(group->width() == all[0]->width());
  CHECK(group->height() == 2 * all[0]->height() + gap);
}
