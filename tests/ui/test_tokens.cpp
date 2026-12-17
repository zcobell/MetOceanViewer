// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The design tokens (src/ui/qml/design/Tokens.qml; docs/gui-design.md
// §6.1), read from the singleton as QML loads it: the WCAG contrast of the
// color roles in both themes, the lists other layers index, the body size
// the application font uses, and the two inputs.

#include <QColor>
#include <QList>
#include <QObject>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <string>
#include <tuple>
#include <utility>

#include "mov/core/hwm.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/ui/fonts.hpp"
#include "mov/view/palette.hpp"

using mov::test::QuickHarness;
using mov::test::require_loaded;

namespace {

// ---- WCAG 2.2 contrast (https://www.w3.org/TR/WCAG22/#dfn-contrast-ratio)

/// An sRGB channel in [0, 1], linearized.
double linear(double channel) {
  return channel <= 0.04045 ? channel / 12.92
                            : std::pow((channel + 0.055) / 1.055, 2.4);
}

/// The relative luminance of an opaque color.
double luminance(const QColor& color) {
  return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) +
         0.0722 * linear(color.blueF());
}

/// The contrast ratio of two opaque colors, 1 to 21, whichever is lighter.
double contrast(const QColor& a, const QColor& b) {
  const double la = luminance(a);
  const double lb = luminance(b);
  return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

// ---- the basemaps the themes show by default (docs/gui-design.md §5.1) ----

/// Land (the style's background) and water (its `water` fill layer).
struct Basemap {
  const char* name = "";
  QColor land;
  QColor water;
};

// OpenFreeMap `positron` and `dark`, the light and the dark theme's
// basemaps (decision 61), as their styles at
// https://tiles.openfreemap.org/styles/<name> set them (2026-12-17).
const Basemap positron{
    .name = "positron", .land = {242, 243, 240}, .water = {194, 200, 202}};
const Basemap dark_matter{
    .name = "dark", .land = {12, 12, 12}, .water = {27, 27, 29}};

// ---- the tokens -----------------------------------------------------------

/// The Tokens singleton of a fresh engine.
class Tokens {
 public:
  Tokens() : tokens_{singleton(harness_)} {}

  void set(const char* input, bool value) {
    REQUIRE(tokens_->setProperty(input, value));
  }

  [[nodiscard]] QVariant value(const char* name) const {
    const QVariant read = tokens_->property(name);
    INFO("Tokens." << name);
    REQUIRE(read.isValid());
    return read;
  }

  [[nodiscard]] QColor color(const char* name) const {
    return value(name).value<QColor>();
  }

  [[nodiscard]] QList<QColor> colors(const char* name) const {
    return value(name).value<QList<QColor>>();
  }

 private:
  static QObject* singleton(QuickHarness& harness) {
    // A component that imports the module, so the engine has it.
    static_cast<void>(require_loaded(harness.load_source(
        "import QtQuick\nimport MetOceanViewer.Design\nItem {}\n")));
    auto* const tokens = harness.engine().singletonInstance<QObject*>(
        "MetOceanViewer.Design", "Tokens");
    REQUIRE(tokens != nullptr);
    return tokens;
  }

  QuickHarness harness_;
  QObject* tokens_;
};

struct Theme {
  const char* name;
  bool dark;
  const Basemap* basemap;
};

const std::array themes{
    Theme{.name = "light", .dark = false, .basemap = &positron},
    Theme{.name = "dark", .dark = true, .basemap = &dark_matter},
};

/// The surfaces text and the focus ring sit on, solid. `surface` is
/// surfaceSolid unless frosted, and frosted it is drawn over the blurred
/// map, which no fixed color stands for.
constexpr std::array surfaces{"surfaceSolid", "surfaceSunken", "surfaceHover",
                              "surfaceSelected"};

void check_at_least(const Tokens& tokens, const char* foreground,
                    const char* background, double minimum) {
  const double ratio =
      contrast(tokens.color(foreground), tokens.color(background));
  INFO(foreground << " on " << background << ": " << ratio << ":1");
  CHECK(ratio >= minimum);
}

void check_at_least(const Tokens& tokens, const char* foreground,
                    const QColor& background, const std::string& where,
                    double minimum) {
  const double ratio = contrast(tokens.color(foreground), background);
  INFO(foreground << " on " << where << ": " << ratio << ":1");
  CHECK(ratio >= minimum);
}

}  // namespace

TEST_CASE("The contrast helper computes WCAG ratios", "[ui][tokens]") {
  const QColor black{Qt::black};
  const QColor white{Qt::white};
  const QColor gray{0x76, 0x76, 0x76};
  const auto near = [](double a, double b) { return std::abs(a - b) < 0.005; };
  CHECK(near(contrast(black, white), 21.0));
  CHECK(near(contrast(white, black), 21.0));
  CHECK(near(contrast(gray, gray), 1.0));
  // #767676 on white: 4.54:1, the lightest gray that passes AA.
  CHECK(near(contrast(gray, white), 4.54));
}

TEST_CASE("Text meets WCAG contrast on every surface, in both themes",
          "[ui][tokens][contrast]") {
  Tokens tokens;
  for (const Theme& theme : themes) {
    INFO("theme " << theme.name);
    tokens.set("dark", theme.dark);
    for (const char* const surface : surfaces) {
      check_at_least(tokens, "textPrimary", surface, 4.5);
      check_at_least(tokens, "textSecondary", surface, 4.5);
      // Non-essential text only.
      check_at_least(tokens, "textTertiary", surface, 3.0);
    }
    check_at_least(tokens, "textOnAccent", "accent", 4.5);
  }
}

TEST_CASE("The focus ring stands out from surfaces and the basemap",
          "[ui][tokens][contrast]") {
  Tokens tokens;
  for (const Theme& theme : themes) {
    INFO("theme " << theme.name);
    tokens.set("dark", theme.dark);
    for (const char* const surface : surfaces) {
      check_at_least(tokens, "focusRing", surface, 3.0);
    }
    const Basemap& map = *theme.basemap;
    check_at_least(tokens, "focusRing", map.land,
                   std::string{map.name} + " land", 3.0);
    check_at_least(tokens, "focusRing", map.water,
                   std::string{map.name} + " water", 3.0);
  }
}

TEST_CASE("Markers and rings stand out from the basemap",
          "[ui][tokens][contrast]") {
  Tokens tokens;
  for (const Theme& theme : themes) {
    INFO("theme " << theme.name);
    tokens.set("dark", theme.dark);
    const Basemap& map = *theme.basemap;
    for (const char* const marker :
         {"coops", "usgs", "ndbc", "selectionRing", "hoverRing"}) {
      check_at_least(tokens, marker, map.land, std::string{map.name} + " land",
                     3.0);
      check_at_least(tokens, marker, map.water,
                     std::string{map.name} + " water", 3.0);
    }
  }
}

TEST_CASE("The project palette has a color for each palette slot",
          "[ui][tokens]") {
  Tokens tokens;
  for (const Theme& theme : themes) {
    INFO("theme " << theme.name);
    tokens.set("dark", theme.dark);
    const QList<QColor> palette = tokens.colors("projectPalette");
    CHECK(std::cmp_equal(palette.size(), mov::view::PaletteSlot::count));
    CHECK(std::ranges::all_of(palette,
                              [](const QColor& c) { return c.isValid(); }));
  }
}

TEST_CASE("The HWM ramp has a color for each error class", "[ui][tokens]") {
  const Tokens tokens;
  // Seven breaks make eight classes (core::ErrorClasses).
  constexpr std::size_t classes =
      std::tuple_size_v<mov::core::ErrorClasses::Breaks> + 1;
  const QList<QColor> ramp = tokens.colors("hwmClasses");
  CHECK(std::cmp_equal(ramp.size(), classes));
  CHECK(std::ranges::all_of(ramp, [](const QColor& c) { return c.isValid(); }));
}

TEST_CASE("The body size is the application font's", "[ui][tokens]") {
  const Tokens tokens;
  CHECK(tokens.value("bodySize").toInt() == mov::ui::body_font_pixel_size);
}

TEST_CASE("Tokens follow their dark and frosted inputs", "[ui][tokens]") {
  Tokens tokens;
  // Light and solid until bound (Main.qml binds dark; G8 frosted).
  CHECK_FALSE(tokens.value("dark").toBool());
  CHECK_FALSE(tokens.value("frosted").toBool());
  const QColor light_solid = tokens.color("surfaceSolid");
  CHECK(tokens.color("surface") == light_solid);

  tokens.set("dark", true);
  const QColor dark_solid = tokens.color("surfaceSolid");
  CHECK(dark_solid != light_solid);
  CHECK(luminance(dark_solid) < luminance(light_solid));
  CHECK(tokens.color("surface") == dark_solid);

  // Frosted, the card's fill lets the blurred map through.
  tokens.set("frosted", true);
  const QColor frosted = tokens.color("surface");
  CHECK(frosted.alphaF() < 1.0F);
  CHECK(frosted.rgb() == dark_solid.rgb());
  CHECK(tokens.color("surfaceSolid") == dark_solid);
}

TEST_CASE("Each engine starts with fresh token inputs", "[ui][tokens]") {
  {
    Tokens tokens;
    tokens.set("dark", true);
    tokens.set("frosted", true);
  }
  const Tokens fresh;
  CHECK_FALSE(fresh.value("dark").toBool());
  CHECK_FALSE(fresh.value("frosted").toBool());
}
