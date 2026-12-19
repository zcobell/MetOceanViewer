// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The bundled fonts (docs/gui-design.md §7): registration, the application
// font, Inter's weights, the self-test's font check, and the Icons singleton
// against the subset icon font. Label qt (offscreen, no GL).

#include <QFont>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QMetaObject>
#include <QMetaProperty>
#include <QObject>
#include <QQmlEngine>
#include <QString>
#include <QStringList>
#include <QUtf8StringView>
#include <QVariant>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <expected>
#include <string>
#include <string_view>

#include "mov/ui/app_identity.hpp"
#include "mov/ui/fonts.hpp"
#include "mov/ui/self_test.hpp"

namespace {

[[nodiscard]] QString qstring(std::string_view text) {
  return QUtf8StringView{text}.toString();
}

const QString inter = qstring(mov::ui::body_font_family);
const QString symbols = qstring(mov::ui::icon_font_family);

// The test main() registered the fonts already; start again from none, so
// the registration checked is this one.
[[nodiscard]] mov::ui::FontRegistration register_again() {
  QFontDatabase::removeAllApplicationFonts();
  return mov::ui::register_fonts();
}

}  // namespace

TEST_CASE("register_fonts registers Inter and Material Symbols Rounded") {
  const mov::ui::FontRegistration fonts = register_again();
  INFO(fonts.families.join(u", ").toStdString());
  CHECK(fonts.failed.isEmpty());
  CHECK(fonts.families.contains(inter));
  CHECK(fonts.families.contains(symbols));
  CHECK(mov::ui::check_fonts(fonts).has_value());
}

TEST_CASE("register_fonts makes Inter at the body size the application font") {
  static_cast<void>(register_again());
  const QFont font = QGuiApplication::font();
  CHECK(font.pixelSize() == mov::ui::body_font_pixel_size);
  // What Qt matched, not only what was asked for.
  CHECK(QFontInfo(font).family() == inter);
}

// The type scale's weights (docs/gui-design.md §6.1) each match their own
// file, not a synthesized Regular.
TEST_CASE("Inter matches weights 400, 500 and 600") {
  static_cast<void>(register_again());
  for (const QFont::Weight weight :
       {QFont::Normal, QFont::Medium, QFont::DemiBold}) {
    QFont font(inter);
    font.setWeight(weight);
    const QFontInfo info(font);
    INFO("weight " << static_cast<int>(weight) << ": matched "
                   << info.family().toStdString() << ' '
                   << info.styleName().toStdString());
    CHECK(info.family() == inter);
    CHECK(info.weight() == weight);
  }
}

TEST_CASE("The self-test's font check names what is missing") {
  using mov::ui::FontRegistration;
  SECTION("both families") {
    const auto outcome = mov::ui::check_fonts(
        FontRegistration{.families = {inter, symbols}, .failed = {}});
    REQUIRE(outcome.has_value());
    CHECK(*outcome == "Inter, Material Symbols Rounded");
  }
  SECTION("the icon font missing") {
    const auto outcome = mov::ui::check_fonts(
        FontRegistration{.families = {inter}, .failed = {}});
    REQUIRE_FALSE(outcome.has_value());
    CHECK(outcome.error() ==
          "not registered: Material Symbols Rounded (registered: Inter)");
  }
  SECTION("nothing registered") {
    const auto outcome = mov::ui::check_fonts(FontRegistration{});
    REQUIRE_FALSE(outcome.has_value());
    CHECK(outcome.error() ==
          "not registered: Inter, Material Symbols Rounded (registered: "
          "none)");
  }
  SECTION("a file that did not load") {
    const auto outcome = mov::ui::check_fonts(
        FontRegistration{.families = {inter, symbols},
                         .failed = {QStringLiteral(":/fonts/Broken.ttf")}});
    REQUIRE_FALSE(outcome.has_value());
    CHECK(outcome.error() == "cannot load :/fonts/Broken.ttf");
  }
}

// Icons.qml and the subset font are made together by tools/subset_icons.py;
// this checks them together as the application loads them.
TEST_CASE("Every icon of the Icons singleton is a glyph of the icon font") {
  static_cast<void>(register_again());
  QQmlEngine engine;
  auto* const icons = engine.singletonInstance<QObject*>(
      qstring(mov::ui::app_identity::design_module), "Icons");
  REQUIRE(icons != nullptr);
  CHECK(icons->property("fontFamily").toString() == symbols);

  const QFont font(symbols);
  REQUIRE(QFontInfo(font).family() == symbols);
  const QFontMetrics metrics(font);
  const QMetaObject* const type = icons->metaObject();
  int checked = 0;
  for (int index = type->propertyOffset(); index < type->propertyCount();
       ++index) {
    const QMetaProperty property = type->property(index);
    if (std::string_view{property.name()} == "fontFamily") {
      continue;
    }
    if (std::string_view{property.name()} == "filledGlyphs") {
      // Each filled glyph has its own codepoint in the font (G13a).
      const QVariantMap filled = property.read(icons).toMap();
      CHECK_FALSE(filled.isEmpty());
      for (const QVariant& glyph : filled) {
        const auto codepoints = glyph.toString().toUcs4();
        REQUIRE(codepoints.size() == 1);
        CHECK(metrics.inFontUcs4(codepoints.front()));
      }
      continue;
    }
    const auto codepoints = property.read(icons).toString().toUcs4();
    INFO(property.name());
    REQUIRE(codepoints.size() == 1);
    CHECK(metrics.inFontUcs4(codepoints.front()));
    ++checked;
  }
  CHECK(checked > 0);
}
