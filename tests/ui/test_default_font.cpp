// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The application font reaches QML: text that sets no font is body text
// (docs/gui-design.md §6.1, §7), the design system's text controls
// included. quick_main.cpp registers the fonts as the application does.
// The controls run under the Basic style, the one the application's QML
// imports (QtQuick.Controls.Basic; decisions 49 and 80).

#include <QFont>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QUtf8StringView>
#include <catch2/catch_test_macros.hpp>

#include "mov/test/quick_harness.hpp"
#include "mov/ui/fonts.hpp"

using mov::test::QuickHarness;
using mov::test::require_loaded;

TEST_CASE("A Text, a Basic Label and the house labels default to the body font",
          "[ui][fonts]") {
  QuickHarness harness;
  static_cast<void>(require_loaded(harness.load_source(R"(
import QtQuick
import QtQuick.Controls.Basic
import MetOceanViewer.Design

Item {
    width: 200
    height: 120

    Label {
        objectName: "label"
        text: "Label"
        textFormat: Text.PlainText
    }

    Text {
        objectName: "text"
        y: 30
        text: "Text"
        textFormat: Text.PlainText
    }

    TextLabel {
        objectName: "textLabel"
        y: 60
        text: "TextLabel"
    }

    NumberLabel {
        objectName: "numberLabel"
        y: 90
        text: "12.5"
    }
}
)")));
  const QString body = QUtf8StringView{mov::ui::body_font_family}.toString();
  for (const QString& name :
       {QStringLiteral("label"), QStringLiteral("text"),
        QStringLiteral("textLabel"), QStringLiteral("numberLabel")}) {
    const QQuickItem* const item = harness.find(name);
    INFO(name.toStdString());
    REQUIRE(item != nullptr);
    const auto font = item->property("font").value<QFont>();
    CHECK(font.family() == body);
    CHECK(font.pixelSize() == mov::ui::body_font_pixel_size);
  }
}
