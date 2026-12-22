// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house ProgressBar (src/ui/qml/design/ProgressBar.qml;
// docs/gui-design.md §6.4), on the control checklist: its required name,
// its role, its colors in both themes, not focusable; determinate, the
// fill; indeterminate, a runner that crosses a track laid out or resized
// after it started.

#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>

#include "control_checklist.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;
using namespace std::chrono_literals;

namespace {

const QByteArray bars = R"(
  Column {
    width: 200
    Button { objectName: "before"; text: "Before" }
    ProgressBar {
      objectName: "known"
      width: 200
      label: "Reading gauges.imeds"
      value: 0.25
    }
    ProgressBar {
      objectName: "unknown"
      width: 0
      label: "Detecting the format"
      indeterminate: true
    }
    Button { objectName: "after"; text: "After" }
  }
)";

[[nodiscard]] QQuickItem& piece(const QuickHarness& harness, const char* bar,
                                const char* name) {
  return *item_in(*item_named(harness, bar), name);
}

}  // namespace

TEST_CASE("ProgressBar requires its name and gives its role",
          "[ui][controls]") {
  check_requires("ProgressBar {}", "label");
  QuickHarness harness;
  static_cast<void>(load_controls(harness, bars));
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  Button \"Before\"\n"
        "  ProgressBar \"Reading gauges.imeds\"\n"
        "  ProgressBar \"Detecting the format\"\n"
        "  Button \"After\"\n");
}

TEST_CASE("ProgressBar takes no focus", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, bars));
  check_tab_order_and_ring(harness, *item_named(harness, "before"),
                           *item_named(harness, "after"));
}

TEST_CASE("A determinate ProgressBar fills its share of the track",
          "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, bars));
  const QQuickItem& fill = piece(harness, "known", "fill");
  CHECK(fill.isVisible());
  CHECK(fill.width() == 50.0);
  CHECK_FALSE(piece(harness, "known", "runner").isVisible());
  for (const bool dark : {false, true}) {
    INFO((dark ? "dark" : "light"));
    set_token_input(harness, "dark", dark);
    CHECK(color_of(fill) == token_color(harness, "accent"));
    CHECK(color_of(*part(*item_named(harness, "known"), "background")) ==
          token_color(harness, "surfaceHover"));
  }
  REQUIRE(item_named(harness, "known")->setProperty("value", 1.0));
  CHECK(fill.width() == 200.0);
}

TEST_CASE(
    "An indeterminate ProgressBar's runner crosses the track as laid "
    "out",
    "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(load_controls(harness, bars));
  QQuickItem& bar = *item_named(harness, "unknown");
  QQuickItem& runner = piece(harness, "unknown", "runner");
  CHECK(runner.isVisible());
  CHECK_FALSE(piece(harness, "unknown", "fill").isVisible());
  // Started at 0 wide, then laid out: it runs across the whole width.
  bar.setWidth(300);
  CHECK(runner.width() == 100.0);
  REQUIRE(drive_until([&] { return runner.x() > 150.0; }, 10s));
  REQUIRE(drive_until([&] { return runner.x() < 0.0; }, 10s));
  // Resized while it runs: the new width.
  bar.setWidth(600);
  REQUIRE(drive_until([&] { return runner.x() > 450.0; }, 10s));
}
