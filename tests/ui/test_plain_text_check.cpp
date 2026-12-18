// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The run-time plain-text check (mov/test/plain_text.hpp; decision S10),
// which every QuickHarness runs when it is destroyed: it finds the text
// items that are not plain wherever they come from. Each case makes them
// plain before its harness is destroyed, or the check would fail it.

#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>
#include <string>

#include "mov/test/quick_harness.hpp"

using mov::test::QuickHarness;
using mov::test::require_loaded;

namespace {

/// Sets every text item under `root` to plain text, so the harness's own
/// check passes once a case has examined what it found.
void make_plain(const QObject& root) {
  for (QQuickItem* const item : root.findChildren<QQuickItem*>()) {
    if (item->inherits("QQuickText") or item->inherits("QQuickTextEdit")) {
      // PlainText is 0 in both TextFormat enums.
      REQUIRE(item->setProperty("textFormat", 0));
    }
  }
}

/// What the check reports, one item per line.
std::string found(const QuickHarness& harness) {
  return harness.non_plain_text().join(u'\n').toStdString();
}

}  // namespace

TEST_CASE("The plain-text check finds every text item that is not plain",
          "[ui][harness]") {
  QuickHarness harness;
  const QObject* const root = &require_loaded(harness.load_source(R"(
import QtQuick
Item {
    width: 200
    height: 100
    Text { text: "<b>auto</b>" }
    Text { text: "plain"; textFormat: Text.PlainText }
    Text { text: "styled"; textFormat: Text.StyledText }
    TextEdit { text: "rich"; textFormat: TextEdit.RichText }
    TextEdit { text: "plain edit"; textFormat: TextEdit.PlainText }
}
)"));
  CHECK(found(harness) ==
        "QQuickText \"<b>auto</b>\" AutoText in QQuickItem\n"
        "QQuickText \"styled\" StyledText in QQuickItem\n"
        "QQuickTextEdit \"rich\" RichText in QQuickItem");
  make_plain(*root);
  CHECK(harness.non_plain_text().isEmpty());
}

TEST_CASE("The plain-text check sees the text inside Basic controls",
          "[ui][harness]") {
  QuickHarness harness;
  const QObject* const root = &require_loaded(harness.load_source(R"(
import QtQuick
import QtQuick.Controls.Basic
Item {
    width: 200
    height: 100
    Button { text: "OK" }
}
)"));
  // The Basic Button's IconLabel makes a label and leaves it AutoText.
  CHECK(found(harness) ==
        "QQuickMnemonicLabel \"OK\" AutoText in QQuickIconLabel");
  make_plain(*root);
}

TEST_CASE("The plain-text check sees a closed popup's content",
          "[ui][harness]") {
  QuickHarness harness;
  const QObject* const root = &require_loaded(harness.load_source(R"(
import QtQuick
import QtQuick.Templates as T
Item {
    width: 200
    height: 100
    T.Popup {
        Text { text: "hidden" }
    }
}
)"));
  REQUIRE(harness.non_plain_text().size() == 1);
  CHECK(harness.non_plain_text().front().startsWith(
      QStringLiteral("QQuickText \"hidden\" AutoText in ")));
  make_plain(*root);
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
  CHECK(harness.non_plain_text().isEmpty());
}
