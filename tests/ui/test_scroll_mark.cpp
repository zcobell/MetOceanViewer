// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The house ScrollMark (src/ui/qml/design/ScrollMark.qml; docs/gui-design.md
// §6.4): shown while the content is taller than the view, at its right edge;
// nothing to screen readers and no tab stop.

#include <QByteArray>
#include <QObject>
#include <QQuickItem>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <string>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;
using Catch::Approx;

TEST_CASE("ScrollMark shows where the view is", "[ui][controls]") {
  QuickHarness harness;
  static_cast<void>(require_loaded(harness.load_source(R"(
    import QtQuick
    import QtQuick.Templates as T
    import MetOceanViewer.Design
    Flickable {
      objectName: "view"
      width: 200
      height: 100
      contentWidth: 200
      contentHeight: 100
      T.ScrollIndicator.vertical: ScrollMark { objectName: "mark" }
    }
  )")));
  REQUIRE(harness.show());
  QQuickItem& view = *item_named(harness, "view");
  const QQuickItem& mark = *item_named(harness, "mark");
  const QQuickItem& bar = *part(mark, "contentItem");
  // All of the content is in view.
  CHECK_FALSE(bar.isVisible());
  CHECK(harness.accessibility_tree().toStdString() == "Window \"\"\n");

  view.setProperty("contentHeight", 400.0);
  CHECK(bar.isVisible());
  CHECK(mark.x() + mark.width() == Approx(view.width()));
  CHECK(bar.height() == Approx(25.0));
  CHECK(bar.y() == Approx(0.0));
  view.setProperty("contentY", 300.0);
  CHECK(bar.y() == Approx(75.0));
  CHECK(harness.accessibility_tree().toStdString() == "Window \"\"\n");
}
