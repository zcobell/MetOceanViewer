// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The About dialog (src/ui/qml/AboutDialog.qml), a DialogFrame: its title
// and Close button are the frame's, so every text in it is plain
// (decision S10; the harness checks every text item), and it opens and
// closes. DialogFrame's test covers the rest.

#include <QObject>
#include <QQuickItem>
#include <QString>
#include <catch2/catch_test_macros.hpp>

#include "control_checklist.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;

namespace {

/// Loads the About dialog in a window and opens it.
QObject* open_about_dialog(QuickHarness& harness) {
  static_cast<void>(require_loaded(harness.load_source(R"(
import QtQuick
import MetOceanViewer
Item {
    width: 480
    height: 320
    AboutDialog {
        objectName: "about"
    }
}
)")));
  REQUIRE(harness.show());
  QObject* const dialog = popup_named(harness, "about");
  open_popup(*dialog);
  return dialog;
}

}  // namespace

TEST_CASE("The About dialog is a house dialog named by its plain title",
          "[ui][about]") {
  QuickHarness harness;
  const QObject* const dialog = open_about_dialog(harness);
  const QString title = dialog->property("title").toString();
  CHECK(title.startsWith(QStringLiteral("About ")));
  CHECK(harness.non_plain_text().isEmpty());
  const QString tree = harness.accessibility_tree();
  CHECK(tree.contains(QStringLiteral("Dialog \"") + title + u'"'));
  CHECK(tree.contains(QStringLiteral("Button \"Close\"")));
  CHECK(tree.contains(QStringLiteral("StaticText \"Version ")));
}

TEST_CASE("The About dialog's Close button closes it", "[ui][about]") {
  QuickHarness harness;
  const QObject* const dialog = open_about_dialog(harness);
  harness.click(*item_named(harness, "closeButton"));
  CHECK(wait_until_open(*dialog, false));
}

TEST_CASE("Escape closes the About dialog", "[ui][about]") {
  QuickHarness harness;
  const QObject* const dialog = open_about_dialog(harness);
  harness.press_key(Qt::Key_Escape);
  CHECK(wait_until_open(*dialog, false));
}
