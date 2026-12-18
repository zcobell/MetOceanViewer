// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The run-time plain-text check (mov/test/plain_text.hpp; decision S10),
// which every QuickHarness runs when it is destroyed: it finds the text
// items that are not plain wherever they come from. Each case that makes
// some expects them (expect_non_plain_text), so that its harness does not
// fail it.

#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>
#include <string>

#include "mov/test/quick_harness.hpp"

using mov::test::QuickHarness;
using mov::test::require_loaded;

namespace {

/// What the check reports, one item per line.
std::string found(const QuickHarness& harness) {
  return harness.non_plain_text().join(u'\n').toStdString();
}

}  // namespace

TEST_CASE("The plain-text check finds every text item that is not plain",
          "[ui][harness]") {
  QuickHarness harness;
  static_cast<void>(require_loaded(harness.load_source(R"(
import QtQuick
Item {
    width: 200
    height: 100
    Text { text: "<b>auto</b>" }
    Text { text: "plain"; textFormat: Text.PlainText }
    Text { objectName: "styled"; text: "styled"; textFormat: Text.StyledText }
    TextEdit { text: "rich"; textFormat: TextEdit.RichText }
    TextEdit { text: "plain edit"; textFormat: TextEdit.PlainText }
    TextInput { text: "<i>input</i>" }
}
)")));
  harness.expect_non_plain_text();
  // A TextInput has no format: never reported. A rich TextEdit's text
  // is reported as it shows, not as its HTML.
  CHECK(found(harness) ==
        "QQuickText \"<b>auto</b>\" AutoText in QQuickItem (from probe.qml)\n"
        "QQuickText \"styled\" StyledText in QQuickItem (named \"styled\", "
        "from probe.qml)\n"
        "QQuickTextEdit \"rich\" RichText in QQuickItem (from probe.qml)");
}

TEST_CASE("The plain-text check sees the text inside Basic controls",
          "[ui][harness]") {
  QuickHarness harness;
  static_cast<void>(require_loaded(harness.load_source(R"(
import QtQuick
import QtQuick.Controls.Basic as Basic
Item {
    width: 200
    height: 100
    Basic.Button { text: "OK" }
}
)")));
  harness.expect_non_plain_text();
  // The Basic Button's IconLabel makes a label and leaves it AutoText.
  CHECK(found(harness) ==
        "QQuickMnemonicLabel \"OK\" AutoText in QQuickIconLabel (named "
        "\"label\")");
}

TEST_CASE("The plain-text check sees a closed popup's content",
          "[ui][harness]") {
  QuickHarness harness;
  static_cast<void>(require_loaded(harness.load_source(R"(
import QtQuick
import QtQuick.Templates as T
Item {
    width: 200
    height: 100
    T.Popup {
        Text { text: "hidden" }
    }
}
)")));
  harness.expect_non_plain_text();
  CHECK(found(harness) ==
        "QQuickText \"hidden\" AutoText in QQuickContentItem (from "
        "probe.qml)");
}

// A popup whose QObject parent is outside the loaded component's object
// tree (here a delegate, which the Repeater makes) is found through the
// item it belongs to, closed or open.
TEST_CASE("The plain-text check sees a popup made outside the component",
          "[ui][harness]") {
  QuickHarness harness;
  static_cast<void>(require_loaded(harness.load_source(R"(
import QtQuick
import QtQuick.Templates as T
Item {
    width: 200
    height: 100
    Repeater {
        model: 1
        Item {
            T.Popup {
                Text { text: "in a delegate" }
            }
        }
    }
}
)")));
  harness.expect_non_plain_text();
  CHECK(found(harness) ==
        "QQuickText \"in a delegate\" AutoText in QQuickContentItem (from "
        "probe.qml)");
}

// The attached ToolTip's one instance belongs to the engine, outside the
// window and the loaded component; the qml_plain_text gate rejects its
// use in our QML, and this check still finds it.
TEST_CASE("The plain-text check sees the attached ToolTip", "[ui][harness]") {
  QuickHarness harness;
  static_cast<void>(require_loaded(harness.load_source(R"(
import QtQuick
import QtQuick.Controls.Basic as Basic
Item {
    width: 200
    height: 100
    Basic.ToolTip.text: "<b>hint</b>"
    Basic.ToolTip.visible: true
}
)")));
  harness.expect_non_plain_text();
  // Basic's ToolTip.qml; its text is set only when it opens.
  CHECK(found(harness) ==
        "QQuickText \"\" AutoText in QQuickPopupItem (from ToolTip.qml)");
}

TEST_CASE("The design system's text controls pass the plain-text check",
          "[ui][harness]") {
  QuickHarness harness;
  static_cast<void>(require_loaded(harness.load_source(R"(
import QtQuick
import MetOceanViewer.Design
Item {
    width: 200
    height: 100
    TextLabel { text: "<b>label</b>" }
    NumberLabel { text: "1.5" }
    Icon { glyph: Icons.info }
}
)")));
  CHECK(found(harness).empty());
}
