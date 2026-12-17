// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The design system's text controls (src/ui/qml/design/; docs/gui-design.md
// §6.3, §6.4): TextLabel, NumberLabel and Icon. Plain text whatever the
// text, colors from Tokens, what a screen reader sees.

#include <QColor>
#include <QFont>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QUtf8StringView>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include "mov/test/quick_harness.hpp"
#include "mov/ui/fonts.hpp"

using mov::test::QuickHarness;
using mov::test::require_loaded;

namespace {

// Text that renders as markup unless the format is plain.
const QString markup = QStringLiteral("<b>bold</b> &amp; <i>more</i>");

// Text.PlainText, as QQuickText::TextFormat numbers it.
constexpr int plain_text = 0;

QObject& tokens_of(QuickHarness& harness) {
  auto* const tokens = harness.engine().singletonInstance<QObject*>(
      "MetOceanViewer.Design", "Tokens");
  REQUIRE(tokens != nullptr);
  return *tokens;
}

QColor token_color(QuickHarness& harness, const char* name) {
  return tokens_of(harness).property(name).value<QColor>();
}

}  // namespace

TEST_CASE("TextLabel shows its text as plain text", "[ui][design]") {
  QuickHarness harness;
  const QObject* const label = &require_loaded(harness.load(
      QStringLiteral("MetOceanViewer.Design"), QStringLiteral("TextLabel"),
      {{QStringLiteral("text"), markup}}));
  REQUIRE(harness.show());
  CHECK(label->property("textFormat").toInt() == plain_text);
  // Markup would drop the tags from the text Qt lays out.
  CHECK(label->property("text").toString() == markup);
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  StaticText \"<b>bold</b> &amp; <i>more</i>\"\n");
}

TEST_CASE("TextLabel is body text in the primary color, in both themes",
          "[ui][design]") {
  QuickHarness harness;
  const QObject* const label = &require_loaded(harness.load(
      QStringLiteral("MetOceanViewer.Design"), QStringLiteral("TextLabel"),
      {{QStringLiteral("text"), QStringLiteral("Station")}}));
  const auto font = label->property("font").value<QFont>();
  CHECK(font.family() == QUtf8StringView{mov::ui::body_font_family}.toString());
  CHECK(font.pixelSize() == mov::ui::body_font_pixel_size);
  CHECK(label->property("color").value<QColor>() ==
        token_color(harness, "textPrimary"));
  REQUIRE(tokens_of(harness).setProperty("dark", true));
  CHECK(label->property("color").value<QColor>() ==
        token_color(harness, "textPrimary"));
}

TEST_CASE("NumberLabel uses tabular digits, plain text", "[ui][design]") {
  QuickHarness harness;
  const QObject* const number = &require_loaded(harness.load(
      QStringLiteral("MetOceanViewer.Design"), QStringLiteral("NumberLabel"),
      {{QStringLiteral("text"), QStringLiteral("1.25")}}));
  REQUIRE(harness.show());
  CHECK(number->property("textFormat").toInt() == plain_text);
  const auto font = number->property("font").value<QFont>();
  CHECK(font.featureValue(QFont::Tag{"tnum"}) == 1);
  // The feature keeps the application font and the body size.
  CHECK(font.family() == QUtf8StringView{mov::ui::body_font_family}.toString());
  CHECK(font.pixelSize() == mov::ui::body_font_pixel_size);
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  StaticText \"1.25\"\n");
}

TEST_CASE("Icon draws a symbol of the icon font, hidden from screen readers",
          "[ui][design]") {
  QuickHarness harness;
  static_cast<void>(require_loaded(harness.load_source(R"(
import QtQuick
import MetOceanViewer.Design

Item {
    width: 100
    height: 40

    Icon {
        objectName: "plain"
        glyph: Icons.search
    }

    Icon {
        objectName: "filled"
        x: 40
        glyph: Icons.star
        filled: true
        size: 32
        weight: 600
    }
}
)")));
  REQUIRE(harness.show());
  const QQuickItem* const plain = harness.find(QStringLiteral("plain"));
  const QQuickItem* const filled = harness.find(QStringLiteral("filled"));
  REQUIRE(plain != nullptr);
  REQUIRE(filled != nullptr);

  CHECK(plain->property("text").toString() == QStringLiteral(""));
  CHECK(plain->property("textFormat").toInt() == plain_text);
  CHECK(plain->property("color").value<QColor>() ==
        token_color(harness, "textSecondary"));
  const auto plain_font = plain->property("font").value<QFont>();
  CHECK(plain_font.family() ==
        QUtf8StringView{mov::ui::icon_font_family}.toString());
  CHECK(plain_font.pixelSize() ==
        tokens_of(harness).property("iconSize").toInt());
  CHECK(plain_font.variableAxisValue(QFont::Tag{"FILL"}) == 0.0F);
  CHECK(plain_font.variableAxisValue(QFont::Tag{"wght"}) == 400.0F);
  CHECK(plain_font.variableAxisValue(QFont::Tag{"opsz"}) == 20.0F);

  const auto filled_font = filled->property("font").value<QFont>();
  CHECK(filled_font.pixelSize() == 32);
  CHECK(filled_font.variableAxisValue(QFont::Tag{"FILL"}) == 1.0F);
  CHECK(filled_font.variableAxisValue(QFont::Tag{"wght"}) == 600.0F);
  // The optical size follows the pixel size.
  CHECK(filled_font.variableAxisValue(QFont::Tag{"opsz"}) == 32.0F);

  // Decoration: the control around an icon carries the name.
  CHECK(harness.accessibility_tree().toStdString() == "Window \"\"\n");
}

TEST_CASE("Icon keeps its optical size inside the font's range",
          "[ui][design]") {
  QuickHarness harness;
  static_cast<void>(require_loaded(harness.load_source(R"(
import QtQuick
import MetOceanViewer.Design

Item {
    width: 100
    height: 80

    Icon {
        objectName: "small"
        glyph: Icons.info
        size: 12
    }

    Icon {
        objectName: "large"
        glyph: Icons.info
        size: 64
    }
}
)")));
  const QQuickItem* const small = harness.find(QStringLiteral("small"));
  const QQuickItem* const large = harness.find(QStringLiteral("large"));
  REQUIRE(small != nullptr);
  REQUIRE(large != nullptr);
  CHECK(small->property("font").value<QFont>().variableAxisValue(
            QFont::Tag{"opsz"}) == 20.0F);
  CHECK(large->property("font").value<QFont>().variableAxisValue(
            QFont::Tag{"opsz"}) == 48.0F);
}
