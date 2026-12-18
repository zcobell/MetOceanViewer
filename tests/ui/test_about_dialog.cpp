// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The About dialog (src/ui/qml/AboutDialog.qml): its title and Close
// button are house controls, so every text in it is plain (decision S10;
// the harness checks every text item), and it opens and closes.

#include <QObject>
#include <QQuickItem>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>

#include "control_checklist.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

using namespace mov::test;
using namespace std::chrono_literals;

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
  QObject* const dialog = harness.find_object(QStringLiteral("about"));
  REQUIRE(dialog != nullptr);
  REQUIRE(QMetaObject::invokeMethod(dialog, "open"));
  REQUIRE(drive_until([dialog] { return dialog->property("opened").toBool(); },
                      5s));
  return dialog;
}

}  // namespace

TEST_CASE("The About dialog's title and button are plain house text",
          "[ui][about]") {
  QuickHarness harness;
  const QObject* const dialog = open_about_dialog(harness);
  const QString title = dialog->property("title").toString();
  CHECK(title.startsWith(QStringLiteral("About ")));
  // The title is a TextLabel in the header: no Basic Label is made.
  const QQuickItem* const header = part(*dialog, "header");
  CHECK(header->inherits("QQuickText"));
  CHECK(header->property("text").toString() == title);
  CHECK(harness.non_plain_text().isEmpty());
  CHECK(harness.accessibility_tree().contains(
      QStringLiteral("Button \"Close\"")));
}

TEST_CASE("The About dialog's Close button closes it", "[ui][about]") {
  QuickHarness harness;
  const QObject* const dialog = open_about_dialog(harness);
  harness.click(*text_item(*dialog, QStringLiteral("Close")));
  CHECK(drive_until(
      [dialog] { return not dialog->property("visible").toBool(); }, 5s));
}

TEST_CASE("Escape closes the About dialog", "[ui][about]") {
  QuickHarness harness;
  const QObject* const dialog = open_about_dialog(harness);
  harness.press_key(Qt::Key_Escape);
  CHECK(drive_until(
      [dialog] { return not dialog->property("visible").toBool(); }, 5s));
}
