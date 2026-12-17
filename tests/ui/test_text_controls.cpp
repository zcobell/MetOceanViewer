// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The design system's text controls (src/ui/qml/design/; docs/gui-design.md
// §6.3, §6.4): TextLabel, NumberLabel and Icon. Plain text whatever the
// text, colors from Tokens, what a screen reader sees.

#include <QByteArray>
#include <QColor>
#include <QFont>
#include <QMetaEnum>
#include <QMetaObject>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QUtf8StringView>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include "mov/test/design.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/ui/fonts.hpp"

using mov::test::design_tokens;
using mov::test::load_design;
using mov::test::QuickHarness;
using mov::test::require_loaded;

namespace {

// Text that renders as markup unless the format is plain.
const QString markup = QStringLiteral("<b>bold</b> &amp; <i>more</i>");

/// The value of `key` in the enum `enum_name` of `object`'s type (Qt Quick's
/// Text.TextFormat, Text.TextElideMode), as its meta-object numbers it.
int enum_value(const QObject& object, const char* enum_name, const char* key) {
  const QMetaObject& meta = *object.metaObject();
  const int index = meta.indexOfEnumerator(enum_name);
  INFO(enum_name);
  REQUIRE(index >= 0);
  bool found = false;
  const int value = meta.enumerator(index).keyToValue(key, &found);
  INFO(key);
  REQUIRE(found);
  return value;
}

/// Whether `text` (a Text) shows its text as plain text.
bool is_plain_text(const QObject& text) {
  return text.property("textFormat").toInt() ==
         enum_value(text, "TextFormat", "PlainText");
}

QColor token_color(QuickHarness& harness, const char* name) {
  return design_tokens(harness).property(name).value<QColor>();
}

float axis(const QQuickItem& icon, QFont::Tag tag) {
  return icon.property("font").value<QFont>().variableAxisValue(tag);
}

/// Loads the Icon of `properties` alone, its glyph Icons.info. A pointer,
/// never null: GCC takes a reference bound to the result for a dangling one.
const QQuickItem* load_icon(QuickHarness& harness,
                            const QByteArray& properties) {
  static_cast<void>(require_loaded(harness.load_source(
      "import QtQuick\nimport MetOceanViewer.Design\n"
      "Item {\n  width: 100\n  height: 80\n"
      "  Icon {\n    objectName: \"icon\"\n    glyph: Icons.info\n" +
      properties + "  }\n}\n")));
  const QQuickItem* const icon = harness.find(QStringLiteral("icon"));
  REQUIRE(icon != nullptr);
  return icon;
}

}  // namespace

TEST_CASE("TextLabel shows its text as plain text", "[ui][design]") {
  QuickHarness harness;
  const QObject* const label = &load_design(
      harness, QStringLiteral("TextLabel"), {{QStringLiteral("text"), markup}});
  REQUIRE(harness.show());
  CHECK(is_plain_text(*label));
  // The accessibility contract: static text, named by the text as given.
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  StaticText \"<b>bold</b> &amp; <i>more</i>\"\n");
}

TEST_CASE("TextLabel is one line of body text, elided at the right",
          "[ui][design]") {
  QuickHarness harness;
  const QObject* const label =
      &load_design(harness, QStringLiteral("TextLabel"),
                   {{QStringLiteral("text"), QStringLiteral("Station")}});
  const auto font = label->property("font").value<QFont>();
  CHECK(font.family() == QUtf8StringView{mov::ui::body_font_family}.toString());
  CHECK(font.pixelSize() == mov::ui::body_font_pixel_size);
  CHECK(label->property("elide").toInt() ==
        enum_value(*label, "TextElideMode", "ElideRight"));
}

TEST_CASE("TextLabel takes the primary text color, in both themes",
          "[ui][design]") {
  QuickHarness harness;
  const QObject* const label =
      &load_design(harness, QStringLiteral("TextLabel"),
                   {{QStringLiteral("text"), QStringLiteral("Station")}});
  const auto light = label->property("color").value<QColor>();
  CHECK(light == token_color(harness, "textPrimary"));
  REQUIRE(design_tokens(harness).setProperty("dark", true));
  const auto dark = label->property("color").value<QColor>();
  CHECK(dark != light);
  CHECK(dark == token_color(harness, "textPrimary"));
}

TEST_CASE("NumberLabel uses tabular digits, plain text", "[ui][design]") {
  QuickHarness harness;
  const QObject* const number =
      &load_design(harness, QStringLiteral("NumberLabel"),
                   {{QStringLiteral("text"), QStringLiteral("1.25")}});
  REQUIRE(harness.show());
  CHECK(is_plain_text(*number));
  const auto font = number->property("font").value<QFont>();
  CHECK(font.featureValue(QFont::Tag{"tnum"}) == 1);
  // The feature keeps the application font and the body size.
  CHECK(font.family() == QUtf8StringView{mov::ui::body_font_family}.toString());
  CHECK(font.pixelSize() == mov::ui::body_font_pixel_size);
  CHECK(harness.accessibility_tree().toStdString() ==
        "Window \"\"\n"
        "  StaticText \"1.25\"\n");
}

TEST_CASE("Icon draws its glyph in the icon font, secondary color",
          "[ui][design]") {
  QuickHarness harness;
  const QQuickItem* const icon = load_icon(harness, "");
  const auto* const icons = harness.engine().singletonInstance<QObject*>(
      mov::test::design_module, "Icons");
  REQUIRE(icons != nullptr);
  CHECK(icon->property("text") == icons->property("info"));
  CHECK(is_plain_text(*icon));
  CHECK(icon->property("color").value<QColor>() ==
        token_color(harness, "textSecondary"));
  const auto font = icon->property("font").value<QFont>();
  CHECK(font.family() == QUtf8StringView{mov::ui::icon_font_family}.toString());
  CHECK(font.pixelSize() ==
        design_tokens(harness).property("iconSize").toInt());
}

TEST_CASE("Icon sets the font's variable axes from its properties",
          "[ui][design]") {
  SECTION("the defaults") {
    QuickHarness harness;
    const QQuickItem* const icon = load_icon(harness, "");
    CHECK(axis(*icon, "FILL") == 0.0F);
    CHECK(axis(*icon, "wght") == 400.0F);
    CHECK(axis(*icon, "GRAD") == 0.0F);
    CHECK(axis(*icon, "opsz") == 20.0F);
  }
  SECTION("each one set") {
    QuickHarness harness;
    const QQuickItem* const icon =
        load_icon(harness,
                  "    filled: true\n    weight: 600\n    grade: -25\n"
                  "    size: 32\n");
    CHECK(icon->property("font").value<QFont>().pixelSize() == 32);
    CHECK(axis(*icon, "FILL") == 1.0F);
    CHECK(axis(*icon, "wght") == 600.0F);
    CHECK(axis(*icon, "GRAD") == -25.0F);
    // The optical size follows the pixel size.
    CHECK(axis(*icon, "opsz") == 32.0F);
  }
}

TEST_CASE("Icon keeps its optical size inside the font's range",
          "[ui][design]") {
  SECTION("below it") {
    QuickHarness harness;
    const QQuickItem* const icon = load_icon(harness, "    size: 12\n");
    CHECK(icon->property("opticalSizeMin").toInt() == 20);
    CHECK(axis(*icon, "opsz") == 20.0F);
  }
  SECTION("above it") {
    QuickHarness harness;
    const QQuickItem* const icon = load_icon(harness, "    size: 64\n");
    CHECK(icon->property("opticalSizeMax").toInt() == 48);
    CHECK(axis(*icon, "opsz") == 48.0F);
  }
}

TEST_CASE("Icon is hidden from screen readers", "[ui][design]") {
  QuickHarness harness;
  REQUIRE(load_icon(harness, "") != nullptr);
  REQUIRE(harness.show());
  // Decoration: the control around an icon carries the name.
  CHECK(harness.accessibility_tree().toStdString() == "Window \"\"\n");
}
