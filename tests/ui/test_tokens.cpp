// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The design tokens (src/ui/qml/design/Tokens.qml; docs/gui-design.md
// §6.1), read from the singleton as QML loads it: the WCAG contrast of the
// color roles in both themes, the lists other layers index, the body size
// the application font uses, and the two inputs.

#include <QByteArray>
#include <QColor>
#include <QJSValue>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "control_checklist.hpp"
#include "mov/app/chart_color.hpp"
#include "mov/app/layer_color.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station.hpp"
#include "mov/test/design.hpp"
#include "mov/test/message_capture.hpp"
#include "mov/test/must.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/ui/fonts.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/letter_column.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/palette.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/value_axis.hpp"

using mov::test::QuickHarness;

namespace {

// ---- WCAG 2.2 contrast (https://www.w3.org/TR/WCAG22/#dfn-contrast-ratio)

/// An sRGB channel in [0, 1], linearized.
double linear(double channel) {
  return channel <= 0.04045 ? channel / 12.92
                            : std::pow((channel + 0.055) / 1.055, 2.4);
}

/// The relative luminance of an opaque color.
double luminance(const QColor& color) {
  return 0.2126 * linear(static_cast<double>(color.redF())) +
         0.7152 * linear(static_cast<double>(color.greenF())) +
         0.0722 * linear(static_cast<double>(color.blueF()));
}

/// The contrast ratio of two opaque colors, 1 to 21, whichever is lighter.
double contrast(const QColor& a, const QColor& b) {
  const double la = luminance(a);
  const double lb = luminance(b);
  return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

// ---- OKLab (https://bottosson.github.io/posts/oklab/) as someone sees -----

using Rgb = std::array<double, 3>;
using Matrix = std::array<Rgb, 3>;

/// A sight, as a matrix over linear sRGB: of the two common forms of red-green
/// color blindness the full ones (Machado, Oliveira and Fernandes 2009,
/// severity 1).
struct Sight {
  const char* name = "";
  Matrix seen{};
};
constexpr std::array sights{
    Sight{.name = "usual", .seen = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}},
    Sight{.name = "protanopia",
          .seen = {{{0.152286, 1.052583, -0.204868},
                    {0.114503, 0.786281, 0.099216},
                    {-0.003882, -0.048116, 1.051998}}}},
    Sight{.name = "deuteranopia",
          .seen = {{{0.367322, 0.860646, -0.227968},
                    {0.280085, 0.672501, 0.047413},
                    {-0.011820, 0.042940, 0.968881}}}}};

Rgb times(const Matrix& matrix, const Rgb& v) {
  const auto row = [&v](const Rgb& of) {
    return std::inner_product(of.begin(), of.end(), v.begin(), 0.0);
  };
  return {row(matrix[0]), row(matrix[1]), row(matrix[2])};
}

Rgb oklab(const QColor& color, const Sight& sight) {
  Rgb seen = times(sight.seen, {linear(static_cast<double>(color.redF())),
                                linear(static_cast<double>(color.greenF())),
                                linear(static_cast<double>(color.blueF()))});
  std::ranges::transform(seen, seen.begin(),
                         [](double v) { return std::clamp(v, 0.0, 1.0); });
  Rgb cones = times({{{0.4122214708, 0.5363325363, 0.0514459929},
                      {0.2119034982, 0.6806995451, 0.1073969566},
                      {0.0883024619, 0.2817188376, 0.6299787005}}},
                    seen);
  std::ranges::transform(cones, cones.begin(),
                         [](double v) { return std::cbrt(v); });
  return times({{{0.2104542553, 0.7936177850, -0.0040720468},
                 {1.9779984951, -2.4285922050, 0.4505937099},
                 {0.0259040371, 0.7827717662, -0.8086757660}}},
               cones);
}

/// 100 times the distance of two colors in OKLab to that sight.
double oklab_distance(const QColor& a, const QColor& b, const Sight& sight) {
  const Rgb la = oklab(a, sight);
  const Rgb lb = oklab(b, sight);
  return 100.0 * std::hypot(la[0] - lb[0], la[1] - lb[1], la[2] - lb[2]);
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
  Tokens() : tokens_{&singleton(harness_)} {}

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

  [[nodiscard]] QStringList strings(const char* name) const {
    return value(name).value<QStringList>();
  }

  /// Tokens.sourceStyle(source, layer): its color and glyph.
  [[nodiscard]] std::pair<QColor, QString> source_style(
      std::string_view source, const mov::app::LayerColor& layer = {}) const {
    QVariant style;
    REQUIRE(QMetaObject::invokeMethod(
        tokens_, "sourceStyle", Q_RETURN_ARG(QVariant, style),
        Q_ARG(QString, QString::fromUtf8(source.data(), static_cast<qsizetype>(
                                                            source.size()))),
        Q_ARG(QVariant, QVariant::fromValue(layer))));
    const QVariantMap map = style.value<QJSValue>().toVariant().toMap();
    return {map.value(QStringLiteral("color")).value<QColor>(),
            map.value(QStringLiteral("glyph")).toString()};
  }

 private:
  static QObject& singleton(QuickHarness& harness) {
    mov::test::load_design_module(harness);
    return mov::test::design_tokens(harness);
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

/// Checks that `foreground` (a token) has at least `minimum` contrast on
/// `background`, `where` naming it. Both must be opaque: the ratio of a
/// translucent color depends on what is under it.
void check_at_least(const QColor& color, const std::string& foreground,
                    const QColor& background, const std::string& where,
                    double minimum) {
  INFO(foreground << " on " << where);
  REQUIRE(color.alphaF() == 1.0F);
  REQUIRE(background.alphaF() == 1.0F);
  const double ratio = contrast(color, background);
  INFO(ratio << ":1");
  CHECK(ratio >= minimum);
}

/// check_at_least of a token's color.
void check_at_least(const Tokens& tokens, const char* foreground,
                    const QColor& background, const std::string& where,
                    double minimum) {
  check_at_least(tokens.color(foreground), foreground, background, where,
                 minimum);
}

/// check_at_least on another token.
void check_at_least(const Tokens& tokens, const char* foreground,
                    const char* background, double minimum) {
  check_at_least(tokens, foreground, tokens.color(background), background,
                 minimum);
}

/// `fill` drawn over the opaque `under`: a translucent fill (accentSoft)
/// as it shows on the surface under it.
QColor over(const QColor& fill, const QColor& under) {
  const auto alpha = static_cast<double>(fill.alphaF());
  const auto channel = [alpha](double top, double bottom) {
    return (top * alpha) + (bottom * (1.0 - alpha));
  };
  return QColor::fromRgbF(
      static_cast<float>(channel(static_cast<double>(fill.redF()),
                                 static_cast<double>(under.redF()))),
      static_cast<float>(channel(static_cast<double>(fill.greenF()),
                                 static_cast<double>(under.greenF()))),
      static_cast<float>(channel(static_cast<double>(fill.blueF()),
                                 static_cast<double>(under.blueF()))));
}

/// check_at_least on the fill `fill` laid over `surface`, both tokens.
void check_on_fill(const Tokens& tokens, const char* foreground,
                   const char* fill, const char* surface, double minimum) {
  check_at_least(tokens, foreground,
                 over(tokens.color(fill), tokens.color(surface)),
                 std::string{fill} + " over " + surface, minimum);
}

/// check_at_least of `color` on the land and on the water of `map`.
void check_against_basemap(const QColor& color, const std::string& foreground,
                           const Basemap& map, double minimum) {
  check_at_least(color, foreground, map.land, std::string{map.name} + " land",
                 minimum);
  check_at_least(color, foreground, map.water, std::string{map.name} + " water",
                 minimum);
}

/// The same for a token's color.
void check_against_basemap(const Tokens& tokens, const char* foreground,
                           const Basemap& map, double minimum) {
  check_against_basemap(tokens.color(foreground), foreground, map, minimum);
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

// The house controls' foregrounds on their own fills (docs/gui-design.md
// §6.4, item 11), the fills laid over the card surface they sit on. Text
// needs 4.5:1; an icon or a control's shape 3:1 (WCAG 2.2 SC 1.4.11).
TEST_CASE("Control labels and marks meet WCAG contrast on their fills",
          "[ui][tokens][contrast]") {
  Tokens tokens;
  for (const Theme& theme : themes) {
    INFO("theme " << theme.name);
    tokens.set("dark", theme.dark);
    // Button: Secondary (its label; a checked IconButton's icon) and
    // Danger. Primary is textOnAccent on accent, Quiet textPrimary on
    // surfaceSunken: checked above.
    check_on_fill(tokens, "textAccent", "accentSoft", "surfaceSolid", 4.5);
    check_on_fill(tokens, "danger", "dangerSoft", "surfaceSolid", 4.5);
    // A chosen ChoiceRow's caption.
    check_on_fill(tokens, "textPrimary", "accentSoft", "surfaceSolid", 4.5);
    check_at_least(tokens, "textAccent", "surfaceSolid", 4.5);
    // An eye in a hovered row.
    check_at_least(tokens, "textAccent", "surfaceHover", 3.0);
    // A checked box and an on switch against the card; SearchField's
    // focused icon on the field.
    check_at_least(tokens, "accent", "surfaceSolid", 3.0);
    check_at_least(tokens, "accent", "surfaceSunken", 3.0);
    // A toast's kind icon on its surface (solid until G8 frosts it).
    for (const char* const icon :
         {"textAccent", "positive", "warning", "danger"}) {
      check_at_least(tokens, icon, "surfaceSolid", 3.0);
    }
  }
}

// Decision 97: the boundary of an unchecked check box, an off switch and
// an unselected chip (outlineControl) is 3:1 against the card and the
// sunken surface it may sit on (WCAG 2.2 SC 1.4.11), in high contrast too.
TEST_CASE("A control's own outline meets 3:1 on the surfaces behind it",
          "[ui][tokens][contrast]") {
  Tokens tokens;
  for (const Theme& theme : themes) {
    INFO("theme " << theme.name);
    tokens.set("dark", theme.dark);
    for (const bool high_contrast : {false, true}) {
      INFO("high contrast " << high_contrast);
      tokens.set("highContrast", high_contrast);
      check_at_least(tokens, "outlineControl", "surfaceSolid", 3.0);
      check_at_least(tokens, "outlineControl", "surfaceSunken", 3.0);
    }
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
    check_against_basemap(tokens, "focusRing", *theme.basemap, 3.0);
  }
}

TEST_CASE("Markers and rings stand out from the basemap",
          "[ui][tokens][contrast]") {
  Tokens tokens;
  for (const Theme& theme : themes) {
    INFO("theme " << theme.name);
    tokens.set("dark", theme.dark);
    // Every network's marker, by its row of Tokens.sourceStyles.
    for (const mov::view::NetworkInfo& network : mov::view::network_table) {
      const std::string_view token = mov::core::to_token(network.source);
      check_against_basemap(tokens.source_style(token).first,
                            std::string{token}, *theme.basemap, 3.0);
    }
    for (const char* const ring : {"selectionRing", "hoverRing"}) {
      check_against_basemap(tokens, ring, *theme.basemap, 3.0);
    }
  }
}

// A compared station's ring, its letter's disc and the ring round both lie on
// a halo of markerStroke, whatever the map is (docs/chart-design.md §7.3).
TEST_CASE("Compare marks and the rings round them stand out from their halo",
          "[ui][tokens][contrast]") {
  Tokens tokens;
  for (const Theme& theme : themes) {
    for (const bool high_contrast : {false, true}) {
      INFO("theme " << theme.name << ", high contrast " << high_contrast);
      tokens.set("dark", theme.dark);
      tokens.set("highContrast", high_contrast);
      const QList<QColor> slots = tokens.colors("compareSlots");
      for (qsizetype i = 0; i < slots.size(); ++i) {
        check_at_least(slots[i], "slot " + std::to_string(i),
                       tokens.color("markerStroke"), "markerStroke", 3.0);
      }
      check_at_least(tokens, "selectionRing", "markerStroke", 3.0);
      check_at_least(tokens, "hoverRing", "markerStroke", 3.0);
    }
  }
}

// Satellite imagery has no color of its own to test on. These are the medians
// of patches of the USGS National Map's public imagery (2026-12-27).
TEST_CASE("The map's marks and labels read over satellite imagery",
          "[ui][tokens][contrast]") {
  struct Ground {
    const char* name;
    QColor color;
  };
  const std::array grounds{
      Ground{.name = "ocean", .color = {0x0a, 0x15, 0x31}},
      Ground{.name = "bay", .color = {0x36, 0x43, 0x50}},
      Ground{.name = "shelf", .color = {0x29, 0x58, 0x90}},
      Ground{.name = "forest", .color = {0x53, 0x5d, 0x42}},
      Ground{.name = "field", .color = {0xa2, 0x8f, 0x7e}},
      Ground{.name = "city", .color = {0xa3, 0xa5, 0x97}},
      Ground{.name = "beach", .color = {0xed, 0xea, 0xe5}},
      Ground{.name = "cloud", .color = {0xff, 0xff, 0xff}},
  };

  // The marks are the light theme's in both (StationMapStyle), each with an
  // edge of markerStroke: a mark's two colors tell it from each other, and one
  // of them from the ground. The least is white on the city's gray.
  Tokens tokens;
  const QColor edge = tokens.color("markerStroke");
  std::vector<std::pair<std::string, QColor>> marks{
      {"selectionRing", tokens.color("selectionRing")},
      {"hoverRing", tokens.color("hoverRing")}};
  for (const mov::view::NetworkInfo& network : mov::view::network_table) {
    const std::string token{mov::core::to_token(network.source)};
    marks.emplace_back(token, tokens.source_style(token).first);
  }
  const QList<QColor> palette = tokens.colors("projectPalette");
  for (qsizetype i = 0; i < palette.size(); ++i) {
    marks.emplace_back("projectPalette " + std::to_string(i), palette[i]);
  }
  for (const auto& [name, color] : marks) {
    check_at_least(color, name, edge, "markerStroke", 3.0);
    for (const Ground& ground : grounds) {
      INFO(name << " on " << ground.name);
      CHECK(std::max(contrast(color, ground.color),
                     contrast(edge, ground.color)) >= 2.4);
    }
  }

  // The attribution's box is translucent, and the scale bar with its text.
  for (const Theme& theme : themes) {
    tokens.set("dark", theme.dark);
    const auto opacity =
        static_cast<float>(tokens.value("imageryOverlayOpacity").toDouble());
    const auto laid = [opacity](QColor color, const QColor& ground) {
      color.setAlphaF(opacity);
      return over(color, ground);
    };
    const QColor text = tokens.color("textSecondary");
    for (const Ground& ground : grounds) {
      INFO("theme " << theme.name);
      const QColor box = laid(tokens.color("surfaceSolid"), ground.color);
      check_at_least(text, "the attribution", box, ground.name, 4.5);
      check_at_least(laid(text, ground.color), "the scale", box, ground.name,
                     4.5);
    }
  }
}

// The providers' colors are written once, by token (MapPalette.sources).
TEST_CASE("Tokens.mapPalette has the theme's colors", "[ui][tokens]") {
  QuickHarness harness;
  const QObject* const probe =
      &mov::test::require_loaded(harness.load_source(R"(
import QtQuick
import MetOceanViewer.Design

Item {
    readonly property MapPalette shown: Tokens.mapPalette(Tokens.dark)
    readonly property bool same: shown.markerStroke === Tokens.markerStroke
        && shown.selectionRing === Tokens.selectionRing
        && shown.hoverRing === Tokens.hoverRing
        && String(shown.projectPalette) === String(Tokens.projectPalette)
        && shown.sourceFallback === Tokens.sourceFallback
        && Object.keys(shown.sources).every(token =>
            Qt.color(shown.sources[token]) === Tokens.sourceColor(token, null))
    readonly property int sources: Object.keys(shown.sources).length
    readonly property bool apart: Tokens.mapPalette(false).selectionRing !== Tokens.mapPalette(true).selectionRing
}
)"));
  for (const bool dark : {false, true}) {
    mov::test::set_token_input(harness, "dark", dark);
    INFO("dark " << dark);
    CHECK(probe->property("same").toBool());
    CHECK(probe->property("apart").toBool());
    CHECK(std::cmp_equal(probe->property("sources").toInt(),
                         mov::view::network_table.size()));
  }
}

// GlyphSprite's rule: the providers' glyphs have one image name for both
// themes, so their color must not follow the theme. The letters have a name for
// each, so theirs may, and their outline, a theme's surface, is the halo's
// color.
TEST_CASE("The map's sprites have the colors their image names allow",
          "[ui][tokens]") {
  QuickHarness harness;
  // A pointer: -Wdangling-reference cannot see that the harness owns it.
  const QObject* const probe =
      &mov::test::require_loaded(harness.load_source(R"(
import QtQuick
import MetOceanViewer.Design

Item {
    readonly property color glyph: Tokens.textOnAccent
    readonly property color halo: Tokens.markerStroke
    readonly property color outline: Tokens.palette(Tokens.dark, Tokens.highContrast).surface
}
)"));
  const auto color = [probe](const char* name) {
    return probe->property(name).value<QColor>();
  };
  const QColor glyph = color("glyph");
  for (const bool dark : {false, true}) {
    for (const bool high_contrast : {false, true}) {
      INFO("dark " << dark << ", high contrast " << high_contrast);
      mov::test::set_token_input(harness, "dark", dark);
      mov::test::set_token_input(harness, "highContrast", high_contrast);
      CHECK(color("glyph") == glyph);
      CHECK(color("outline") == color("halo"));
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

TEST_CASE("A palette slot keeps its color's name and place", "[ui][tokens]") {
  // A session's file holds a layer's color as the number of its slot
  // (docs/session-format.md). A color can go at the end; one that changes its
  // place changes the layers of every session that was saved.
  const Tokens tokens;
  CHECK(tokens.strings("projectColorNames") ==
        QStringList{"Pink", "Ochre", "Violet", "Teal", "Orange", "Green",
                    "Gray", "Blue"});
}

TEST_CASE("The compare slots are the project palette's first colors",
          "[ui][tokens]") {
  Tokens tokens;
  for (const Theme& theme : themes) {
    INFO("theme " << theme.name);
    tokens.set("dark", theme.dark);
    const QList<QColor> colors = tokens.colors("compareSlots");
    CHECK(colors ==
          tokens.colors("projectPalette").first(mov::view::CompareSlot::count));
  }
}

TEST_CASE("The chart's lines are wider in high contrast", "[ui][tokens]") {
  Tokens tokens;
  CHECK(tokens.value("chartLineWidth").toDouble() == 2.0);
  CHECK(tokens.value("chartSecondaryLineWidth").toDouble() == 1.5);
  CHECK(tokens.value("chartHighlightLineWidth").toDouble() == 3.5);
  CHECK(tokens.value("chartPointSize").toInt() == 4);
  tokens.set("highContrast", true);
  CHECK(tokens.value("chartLineWidth").toDouble() == 3.0);
  CHECK(tokens.value("chartSecondaryLineWidth").toDouble() == 2.5);
  CHECK(tokens.value("chartHighlightLineWidth").toDouble() == 5.0);
  CHECK(tokens.value("chartPointSize").toInt() == 5);
}

TEST_CASE("The patterns of the lines are the ones their rule is worked out for",
          "[ui][tokens]") {
  using mov::view::LinePattern;
  const Tokens tokens;
  const QVariantList dashes = tokens.value("lineDashes").toList();
  constexpr std::array patterns{LinePattern::solid, LinePattern::short_dashes,
                                LinePattern::long_dashes, LinePattern::dotted};
  REQUIRE(std::cmp_equal(dashes.size(), patterns.size()));
  for (const LinePattern pattern : patterns) {
    const auto place = static_cast<qsizetype>(pattern);
    CAPTURE(place);
    const QVariantList shown = dashes[place].toList();
    const auto dash = mov::view::dash_of(pattern);
    REQUIRE(shown.size() == (dash ? 2 : 0));
    if (dash) {
      CHECK(shown[0].toDouble() == dash->dash);
      CHECK(shown[1].toDouble() == dash->gap);
    }
  }
  // A swatch for each.
  CHECK(tokens.value("swatchBars").value<QList<int>>().size() == dashes.size());
  CHECK(tokens.value("swatchBarWidths").value<QList<int>>().size() ==
        dashes.size());
}

TEST_CASE("The letters' column is the one their places are worked out for",
          "[ui][tokens]") {
  const Tokens tokens;
  CHECK(tokens.value("letterDiscSize").toDouble() == mov::view::letter_disc_px);
  CHECK(tokens.value("letterColumnWidth").toDouble() ==
        mov::view::letter_column_px);
}

TEST_CASE("The dashes' limit is worked out for the lines' widths",
          "[ui][tokens]") {
  const Tokens tokens;
  constexpr mov::view::LineWidths widths;
  CHECK(tokens.value("chartLineWidth").toDouble() == widths.observed);
  CHECK(tokens.value("chartSecondaryLineWidth").toDouble() == widths.other);
}

TEST_CASE("The chart's sizes are the approved drawings'", "[ui][tokens]") {
  Tokens tokens;
  const auto size = [&tokens](const char* name) {
    return tokens.value(name).toDouble();
  };
  CHECK(size("chartHeight") == 140.0);
  CHECK(size("chartPaneHeight") == 96.0);
  CHECK(size("chartLowHeight") == 64.0);
  CHECK(size("chartPaneTitleHeight") == 34.0);
  CHECK(size("chartAxisHeight") == 22.0);
  CHECK(size("overviewHeight") == 64.0);
  CHECK(size("crosshairWidth") == 1.0);
  CHECK(size("nowLineWidth") == 1.0);
  tokens.set("highContrast", true);
  CHECK(size("crosshairWidth") == 2.0);
  CHECK(size("nowLineWidth") == 2.0);
}

TEST_CASE("Gridlines are as strong as the axis in high contrast",
          "[ui][tokens]") {
  Tokens tokens;
  CHECK(tokens.color("gridLine") != tokens.color("axisLine"));
  tokens.set("highContrast", true);
  CHECK(tokens.color("gridLine") == tokens.color("axisLine"));
}

TEST_CASE("Pensacola's plots have three value labels or more", "[ui][tokens]") {
  // Its water level and residual over three days, at the drawings' spacing.
  const Tokens tokens;
  CHECK(tokens.value("chartValueSpacing").toDouble() == 24.0);
  const std::array panes{
      std::pair{"chartHeight",
                mov::core::ValueRange{.min = -0.25, .max = 0.78}},
      std::pair{"chartPaneHeight",
                mov::core::ValueRange{.min = -0.12, .max = 0.17}}};
  for (const auto& [height, values] : panes) {
    INFO(height);
    const auto range = mov::test::must(mov::view::autoscale(values));
    const auto ticks = mov::view::value_ticks(
        range,
        {.extent_px = tokens.value(height).toDouble(),
         .min_spacing_px = tokens.value("chartValueSpacing").toDouble()});
    CHECK(ticks.count() >= 3);
  }
}

// WCAG 2.2 SC 1.4.11: a line has to be seen against the card.
TEST_CASE("Every line color stands out from the card",
          "[ui][tokens][contrast]") {
  Tokens tokens;
  for (const Theme& theme : themes) {
    for (const bool high_contrast : {false, true}) {
      INFO("theme " << theme.name << ", high contrast " << high_contrast);
      tokens.set("dark", theme.dark);
      tokens.set("highContrast", high_contrast);
      for (const char* const list :
           {"seriesColors", "compareSlots", "projectPalette"}) {
        const QList<QColor> colors = tokens.colors(list);
        for (qsizetype i = 0; i < colors.size(); ++i) {
          check_at_least(colors[i], std::string{list} + std::to_string(i),
                         tokens.color("surfaceSolid"), "surfaceSolid", 3.0);
        }
      }
    }
  }
}

TEST_CASE("A station's letter can be read on its slot's color",
          "[ui][tokens][contrast]") {
  Tokens tokens;
  for (const Theme& theme : themes) {
    INFO("theme " << theme.name);
    tokens.set("dark", theme.dark);
    const QList<QColor> slots = tokens.colors("compareSlots");
    for (qsizetype i = 0; i < slots.size(); ++i) {
      check_at_least(tokens.color("compareSlotText"), "compareSlotText",
                     slots[i], "slot " + std::to_string(i), 4.5);
    }
  }
}

TEST_CASE("Tokens.palette has a theme's chart colors, whichever is shown",
          "[ui][tokens]") {
  QuickHarness harness;
  static_cast<void>(mov::test::require_loaded(harness.load_source(R"(
import QtQuick
import MetOceanViewer.Design
Item {
    readonly property QtObject light: Tokens.palette(false, false)
    readonly property QtObject dark: Tokens.palette(true, false)
    readonly property QtObject lightContrast: Tokens.palette(false, true)
    readonly property QtObject darkContrast: Tokens.palette(true, true)
}
)")));
  const QObject& probe = harness.root();
  QObject& tokens = mov::test::design_tokens(harness);
  const auto palette = [&probe](const char* name) {
    auto* const found = probe.property(name).value<QObject*>();
    REQUIRE(found != nullptr);
    return found;
  };
  struct Look {
    const char* name;
    bool dark;
    bool high_contrast;
  };
  constexpr std::array looks{
      Look{.name = "light", .dark = false, .high_contrast = false},
      Look{.name = "dark", .dark = true, .high_contrast = false},
      Look{.name = "lightContrast", .dark = false, .high_contrast = true},
      Look{.name = "darkContrast", .dark = true, .high_contrast = true}};
  const auto colors_of = [](const QObject& source) {
    QList<QColor> out;
    for (const char* const color :
         {"textPrimary", "textSecondary", "textTertiary", "gridLine",
          "axisLine", "observed", "predicted", "residual", "compareSlotText"}) {
      INFO(color);
      REQUIRE(source.property(color).isValid());
      out << source.property(color).value<QColor>();
    }
    for (const char* const list : {"seriesColors", "compareSlots"}) {
      INFO(list);
      REQUIRE(source.property(list).isValid());
      out << source.property(list).value<QList<QColor>>();
    }
    return out;
  };

  // Each is the look that was asked for, and stays it under any theme.
  std::vector<QList<QColor>> at_first;
  for (const Look& look : looks) {
    INFO(look.name);
    const QObject& its = *palette(look.name);
    CHECK(its.property("dark").toBool() == look.dark);
    CHECK(its.property("highContrast").toBool() == look.high_contrast);
    at_first.push_back(colors_of(its));
  }
  for (std::size_t i = 0; i < looks.size(); ++i) {
    INFO("shown: " << looks[i].name);
    REQUIRE(tokens.setProperty("dark", looks[i].dark));
    REQUIRE(tokens.setProperty("highContrast", looks[i].high_contrast));
    CHECK(colors_of(tokens) == at_first[i]);
    CHECK(tokens.property("surfaceSolid") ==
          palette(looks[i].name)->property("surface"));
    for (std::size_t other = 0; other < looks.size(); ++other) {
      INFO("palette: " << looks[other].name);
      CHECK(colors_of(*palette(looks[other].name)) == at_first[other]);
    }
  }
}

TEST_CASE("Each kind of series color is looked up in its own palette",
          "[ui][tokens]") {
  using mov::app::ChartColor;
  struct Row {
    ChartColor color;
    const char* palette = nullptr;
    qsizetype index = 0;
  };
  const std::array rows{
      Row{.color = mov::view::SeriesColor{1},
          .palette = "seriesColors",
          .index = 1},
      Row{.color = mov::test::must(mov::view::CompareSlot::make(1)),
          .palette = "compareSlots",
          .index = 1},
      Row{.color = mov::view::LayerColor{mov::test::must(
              mov::view::PaletteSlot::make(1))},
          .palette = "projectPalette",
          .index = 1},
      // None there: the fallback.
      Row{.color = mov::view::SeriesColor{99},
          .palette = "seriesColors",
          .index = 0},
  };
  // Another kind needs a row here, which needs a case in Tokens.seriesColor.
  static_assert(std::variant_size_v<ChartColor::Kind> == 3);
  const QByteArray colored = R"(
import QtQuick
import MetOceanViewer.Design
Item {
    id: probe
    required property var seriesColor
    readonly property color shown: Tokens.seriesColor(probe.seriesColor)
}
)";
  for (const Row& row : rows) {
    INFO(row.palette << ' ' << row.color.index());
    QuickHarness harness;
    static_cast<void>(mov::test::require_loaded(harness.load_source(
        colored,
        {{QStringLiteral("seriesColor"), QVariant::fromValue(row.color)}})));
    CHECK(harness.root().property("shown").value<QColor>() ==
          mov::test::design_tokens(harness)
              .property(row.palette)
              .value<QList<QColor>>()
              .at(row.index));
  }

  // A layer's color of the user's own is in no list.
  QuickHarness harness;
  const ChartColor own = mov::view::LayerColor{
      mov::view::OwnColor{.red = 0x12, .green = 0x34, .blue = 0x56}};
  static_cast<void>(mov::test::require_loaded(harness.load_source(
      colored, {{QStringLiteral("seriesColor"), QVariant::fromValue(own)}})));
  CHECK(harness.root().property("shown").value<QColor>() ==
        QColor{0x12, 0x34, 0x56});
}

TEST_CASE("The series colors: one for each view::SeriesColor", "[ui][tokens]") {
  Tokens tokens;
  for (const Theme& theme : themes) {
    INFO("theme " << theme.name);
    tokens.set("dark", theme.dark);
    const QList<QColor> series = tokens.colors("seriesColors");
    REQUIRE(std::cmp_equal(series.size(), mov::view::series_color_count));
    CHECK(series[0] == tokens.color("observed"));
    CHECK(series[1] == tokens.color("predicted"));
    CHECK(series[2] == tokens.color("residual"));
    // The other series' colors differ from each other.
    CHECK(QSet<QRgb>{series[3].rgb(), series[4].rgb(), series[5].rgb(),
                     series[6].rgb()}
              .size() == 4);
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

// The map shows both at once.
TEST_CASE("An error's class and a network are never one color",
          "[ui][tokens]") {
  // 100 times the distance in OKLab, the measure that the palettes were chosen
  // by.
  constexpr double told_apart = 10.0;
  Tokens tokens;
  for (const Theme& theme : themes) {
    INFO("theme " << theme.name);
    tokens.set("dark", theme.dark);
    const QList<QColor> ramp = tokens.colors("hwmClasses");
    for (const Sight& sight : sights) {
      INFO(sight.name);
      for (const QColor& end : {ramp.front(), ramp.back()}) {
        for (const char* const network : {"coops", "usgs", "ndbc"}) {
          INFO(end.name().toStdString() << " and " << network);
          CHECK(oklab_distance(end, tokens.color(network), sight) >=
                told_apart);
        }
      }
      // Nor are the two ends each other.
      CHECK(oklab_distance(ramp.front(), ramp.back(), sight) >= told_apart);
    }
  }
}

TEST_CASE("A high-water mark can be made out on the map and in a legend",
          "[ui][tokens]") {
  constexpr double graphic = 3.0;
  Tokens tokens;
  for (const Theme& theme : themes) {
    INFO("theme " << theme.name);
    tokens.set("dark", theme.dark);
    const QList<QColor> ramp = tokens.colors("hwmClasses");
    const QColor edge = tokens.color("hwmEdge");
    for (const auto& [ground, where] :
         {std::pair{theme.basemap->land, "land"},
          std::pair{theme.basemap->water, "water"},
          std::pair{tokens.color("surfaceSolid"), "surfaceSolid"}}) {
      check_at_least(tokens, "hwmDry", ground, where, graphic);
      // The ends themselves; of the pale classes between, the edge at least.
      check_at_least(ramp.front(), "the lowest class", ground, where, graphic);
      check_at_least(ramp.back(), "the highest class", ground, where, graphic);
      for (const QColor& fill : ramp) {
        INFO(fill.name().toStdString() << " on " << where);
        CHECK(std::max(contrast(fill, ground), contrast(edge, ground)) >=
              graphic);
      }
    }
  }
}

TEST_CASE("The body size is the application font's", "[ui][tokens]") {
  const Tokens tokens;
  CHECK(tokens.value("bodySize").toInt() == mov::ui::body_font_pixel_size);
}

TEST_CASE("Tokens follow their dark input", "[ui][tokens]") {
  Tokens tokens;
  // Light until bound (Main.qml binds dark).
  CHECK_FALSE(tokens.value("dark").toBool());
  const QColor light_solid = tokens.color("surfaceSolid");
  tokens.set("dark", true);
  const QColor dark_solid = tokens.color("surfaceSolid");
  CHECK(dark_solid != light_solid);
  CHECK(luminance(dark_solid) < luminance(light_solid));
}

TEST_CASE("Frosted, a card's fill is its solid surface at frostOpacity",
          "[ui][tokens]") {
  Tokens tokens;
  // Solid until bound (G8 binds frosted).
  CHECK_FALSE(tokens.value("frosted").toBool());
  for (const Theme& theme : themes) {
    INFO("theme " << theme.name);
    tokens.set("dark", theme.dark);
    tokens.set("frosted", false);
    const QColor solid = tokens.color("surfaceSolid");
    CHECK(tokens.color("surface") == solid);

    // The blurred map shows through.
    tokens.set("frosted", true);
    const QColor frosted = tokens.color("surface");
    const double opacity = tokens.value("frostOpacity").toDouble();
    CHECK(opacity > 0.0);
    CHECK(opacity < 1.0);
    CHECK(std::abs(static_cast<double>(frosted.alphaF()) - opacity) < 0.005);
    CHECK(frosted.rgb() == solid.rgb());
    CHECK(tokens.color("surfaceSolid") == solid);
  }
}

TEST_CASE("Without motion every duration is 0", "[ui][tokens]") {
  constexpr std::array durations{
      std::pair{"durationShort", 120}, std::pair{"durationMedium", 200},
      std::pair{"durationLong", 300}, std::pair{"durationDraw", 800}};
  Tokens tokens;
  for (const bool motion : {true, false}) {
    tokens.set("motion", motion);
    for (const auto& [name, usual] : durations) {
      CHECK(tokens.value(name).toInt() == (motion ? usual : 0));
    }
  }
}

TEST_CASE("Each engine starts with fresh token inputs", "[ui][tokens]") {
  {
    Tokens tokens;
    tokens.set("dark", true);
    tokens.set("frosted", true);
    tokens.set("motion", true);
  }
  const Tokens fresh;
  CHECK_FALSE(fresh.value("dark").toBool());
  CHECK_FALSE(fresh.value("frosted").toBool());
  CHECK_FALSE(fresh.value("motion").toBool());
}

TEST_CASE("Two networks of one country have different colors", "[ui][tokens]") {
  Tokens tokens;
  for (const Theme& theme : themes) {
    INFO("theme " << theme.name);
    tokens.set("dark", theme.dark);
    const auto color = [&tokens](const mov::view::NetworkInfo& network) {
      return tokens.source_style(mov::core::to_token(network.source)).first;
    };
    for (const mov::view::NetworkInfo& a : mov::view::network_table) {
      for (const mov::view::NetworkInfo& b : mov::view::network_table) {
        INFO(a.label << " and " << b.label);
        CHECK((a.source == b.source or a.country != b.country or
               color(a) != color(b)));
      }
    }
  }
}

TEST_CASE("Every source has a style: each provider's and the projects'",
          "[ui][tokens]") {
  Tokens tokens;
  // The token QML spells is app's.
  CHECK(tokens.value("projectSource").toString().toStdString() ==
        mov::app::project_source_token);
  for (const Theme& theme : themes) {
    INFO("theme " << theme.name);
    tokens.set("dark", theme.dark);
    const QColor fallback = tokens.color("sourceFallback");
    for (const mov::view::NetworkInfo& network : mov::view::network_table) {
      const std::string_view token = mov::core::to_token(network.source);
      INFO("source " << token);
      const auto [color, glyph] = tokens.source_style(token);
      CHECK(color.isValid());
      CHECK(color != fallback);
      CHECK_FALSE(glyph.isEmpty());
    }
    // A project layer's color is its palette slot's, or its own.
    const QList<QColor> palette = tokens.colors("projectPalette");
    REQUIRE(std::cmp_equal(palette.size(), mov::view::PaletteSlot::count));
    for (std::size_t slot = 0; slot < mov::view::PaletteSlot::count; ++slot) {
      const auto [color, glyph] = tokens.source_style(
          mov::app::project_source_token,
          mov::view::LayerColor{
              mov::test::must(mov::view::PaletteSlot::make(slot))});
      CHECK(color == palette[static_cast<qsizetype>(slot)]);
      CHECK_FALSE(glyph.isEmpty());
    }
    CHECK(tokens
              .source_style(mov::app::project_source_token,
                            mov::view::LayerColor{mov::view::OwnColor{
                                .red = 1, .green = 2, .blue = 3}})
              .first == QColor(1, 2, 3));
    // A layer that is gone has none.
    CHECK(tokens.source_style(mov::app::project_source_token).first ==
          fallback);
    // No source: the fallback, quietly.
    CHECK(tokens.source_style("").first == fallback);
  }
}

TEST_CASE("A source with no style has the fallback, with a warning",
          "[ui][tokens]") {
  const Tokens tokens;
  const QColor fallback = tokens.color("sourceFallback");
  const mov::test::MessageCapture messages;
  CHECK(tokens.source_style("harmonics").first == fallback);
  CHECK(messages.any_contains("no style for the source harmonics"));
}

TEST_CASE("Project rings stand out from the basemap",
          "[ui][tokens][contrast]") {
  Tokens tokens;
  for (const Theme& theme : themes) {
    INFO("theme " << theme.name);
    tokens.set("dark", theme.dark);
    const QList<QColor> palette = tokens.colors("projectPalette");
    for (qsizetype slot = 0; slot < palette.size(); ++slot) {
      INFO("slot " << slot);
      const Basemap& map = *theme.basemap;
      for (const auto& [where, under] :
           {std::pair{"land", map.land}, std::pair{"water", map.water}}) {
        INFO(map.name << " " << where);
        CHECK(contrast(palette[slot], under) >= 3.0);
      }
    }
  }
}
