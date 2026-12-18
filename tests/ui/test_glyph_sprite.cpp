// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The station sprites (docs/gui-design.md §5.5): render_glyph's image,
// store_sprite's content-addressed files, and GlyphSprite in QML at the
// screen's pixel ratio. tests/ui/CMakeLists.txt runs the "[sprite]" cases
// a second time with QT_SCALE_FACTOR=2 (mov_ui_quick_tests_dpr2): the
// files of a ratio-2 screen.

#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QImage>
#include <QObject>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QString>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QVariant>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>

#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/ui/map/glyph_sprite.hpp"
#include "mov/ui/map/sprite_atlas.hpp"

namespace {

using namespace std::chrono_literals;

const QString icon_font = QStringLiteral("Material Symbols Rounded");
const QString water_drop = QStringLiteral("");

[[nodiscard]] mov::ui::GlyphSpec spec(double ratio,
                                      QColor color = Qt::white) {
  return mov::ui::GlyphSpec{.glyph = water_drop,
                            .font_family = icon_font,
                            .color = color,
                            .pixel_size = 13,
                            .device_pixel_ratio = ratio};
}

/// How many pixels of `image` have any opacity.
[[nodiscard]] int inked(const QImage& image) {
  int count = 0;
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      count += image.pixelColor(x, y).alpha() > 0 ? 1 : 0;
    }
  }
  return count;
}

/// The ratio QT_SCALE_FACTOR asks for; 1 without it.
[[nodiscard]] double expected_ratio() {
  bool ok = false;
  const double factor = qEnvironmentVariable("QT_SCALE_FACTOR").toDouble(&ok);
  return ok ? factor : 1.0;
}

const QDateTime long_ago{QDate{2001, 1, 1}, QTime{0, 0}, QTimeZone::UTC};

}  // namespace

TEST_CASE("render_glyph draws the glyph at the pixel ratio", "[sprite]") {
  const double ratio = GENERATE(1.0, 2.0);
  const QImage image = mov::ui::render_glyph(spec(ratio));
  REQUIRE_FALSE(image.isNull());
  CHECK(image.width() == static_cast<int>(13 * ratio));
  CHECK(image.height() == static_cast<int>(13 * ratio));
  CHECK(image.devicePixelRatio() == ratio);
  // Ink in the middle, none in the corners: centred, inside the square.
  CHECK(inked(image) > image.width() * image.height() / 8);
  const int last = image.width() - 1;
  CHECK(image.pixelColor(0, 0).alpha() == 0);
  CHECK(image.pixelColor(last, last).alpha() == 0);
  CHECK(image.pixelColor(image.width() / 2, image.height() / 2).alpha() > 0);
  // In its color, white.
  CHECK(image.pixelColor(image.width() / 2, image.height() / 2).red() >= 250);
}

TEST_CASE("render_glyph refuses an empty size or ratio", "[sprite]") {
  mov::ui::GlyphSpec empty = spec(1.0);
  empty.pixel_size = 0;
  CHECK(mov::ui::render_glyph(empty).isNull());
  mov::ui::GlyphSpec no_ratio = spec(1.0);
  no_ratio.device_pixel_ratio = 0;
  CHECK(mov::ui::render_glyph(no_ratio).isNull());
}

TEST_CASE("a sprite's file name is its stem and a hash of its pixels",
          "[sprite]") {
  const QImage white = mov::ui::render_glyph(spec(1.0));
  const QString name = mov::ui::sprite_file_name(white, "usgs-1-light");
  CHECK(QRegularExpression{R"(^usgs-1-light-[0-9a-f]{16}\.png$)"}
            .match(name)
            .hasMatch());
  CHECK(mov::ui::sprite_file_name(mov::ui::render_glyph(spec(1.0)),
                                  "usgs-1-light") == name);
  CHECK(mov::ui::sprite_file_name(
            mov::ui::render_glyph(spec(1.0, QColor{0x12, 0xab, 0x34})),
            "usgs-1-light") != name);
  CHECK(mov::ui::sprite_file_name(mov::ui::render_glyph(spec(2.0)),
                                  "usgs-1-light") != name);
}

TEST_CASE("store_sprite writes a sprite once and reuses it", "[sprite]") {
  const QTemporaryDir scratch;
  REQUIRE(scratch.isValid());
  const QString directory = scratch.filePath(QStringLiteral("cache/sprites"));
  const QImage image = mov::ui::render_glyph(spec(2.0));

  const auto stored = mov::ui::store_sprite(image, directory, "ndbc-2-dark");
  REQUIRE(stored.has_value());
  CHECK(QFileInfo{*stored}.dir() == QDir{directory});
  CHECK(QFileInfo{*stored}.fileName() ==
        mov::ui::sprite_file_name(image, "ndbc-2-dark"));
  const QImage read{*stored};
  CHECK(read.size() == image.size());
  // No temporary file left beside it.
  CHECK(QDir{directory}.entryList(QDir::Files) ==
        QStringList{QFileInfo{*stored}.fileName()});

  // The same pixels again: the file is reused as it is, not written.
  {
    QFile file{*stored};
    REQUIRE(file.open(QIODevice::ReadWrite));
    REQUIRE(file.setFileTime(long_ago, QFileDevice::FileModificationTime));
  }
  const auto again = mov::ui::store_sprite(image, directory, "ndbc-2-dark");
  REQUIRE(again.has_value());
  CHECK(*again == *stored);
  CHECK(QFileInfo{*again}.lastModified(QTimeZone::UTC) == long_ago);
}

TEST_CASE("store_sprite reports what it cannot write", "[sprite]") {
  const QTemporaryDir scratch;
  REQUIRE(scratch.isValid());
  // A file where the directory should be.
  const QString blocked = scratch.filePath(QStringLiteral("blocked"));
  {
    QFile file{blocked};
    REQUIRE(file.open(QIODevice::WriteOnly));
  }
  const auto stored = mov::ui::store_sprite(mov::ui::render_glyph(spec(1.0)),
                                            blocked, "usgs-1-light");
  REQUIRE_FALSE(stored.has_value());
  CHECK(stored.error().path == blocked);
  CHECK_FALSE(stored.error().reason.isEmpty());

  const auto no_image = mov::ui::store_sprite(QImage{}, scratch.path(), "x");
  REQUIRE_FALSE(no_image.has_value());
  CHECK(no_image.error().reason == "no image to store");
}

TEST_CASE("GlyphSprite writes the sprite of the screen's ratio and theme",
          "[sprite]") {
  const QTemporaryDir scratch;
  REQUIRE(scratch.isValid());
  mov::test::QuickHarness harness;
  QObject& root = mov::test::require_loaded(harness.load_source(
      R"(
import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

Item {
    id: probe

    required property string directory
    property bool dark: false
    property color tint: "white"
    readonly property GlyphSprite sprite: GlyphSprite {
        name: "usgs"
        glyph: Icons.water_drop
        fontFamily: Icons.fontFamily
        color: probe.tint
        pixelSize: 13
        dark: probe.dark
        devicePixelRatio: Screen.devicePixelRatio
        directory: probe.directory
    }

    width: 40
    height: 40
}
)",
      {{QStringLiteral("directory"), scratch.path()}}));
  REQUIRE(harness.show());
  auto* sprite =
      qvariant_cast<mov::ui::GlyphSprite*>(root.property("sprite"));
  REQUIRE(sprite != nullptr);

  const double ratio = harness.window().devicePixelRatio();
  CHECK(ratio == expected_ratio());
  REQUIRE(mov::test::drive_until(
      [sprite, ratio] {
        return sprite->devicePixelRatio() == ratio and
               not sprite->path().isEmpty() and
               sprite->path().contains(QStringLiteral("-%1-").arg(ratio));
      },
      5s));
  const QString light = sprite->path();
  const QString stem = QStringLiteral("usgs-%1-light-").arg(ratio);
  CHECK(QFileInfo{light}.fileName().startsWith(stem));
  CHECK(QImage{light}.width() == static_cast<int>(13 * ratio));

  SECTION("a theme switch draws once, whatever the number of inputs") {
    const int drawn = sprite->drawn();
    root.setProperty("dark", true);
    root.setProperty("tint", QColor{0x0b, 0x1a, 0x2b});
    REQUIRE(mov::test::drive_until(
        [sprite, light] { return sprite->path() != light; }, 5s));
    CHECK(sprite->drawn() == drawn + 1);
    CHECK(QFileInfo{sprite->path()}.fileName().startsWith(
        QStringLiteral("usgs-%1-dark-").arg(ratio)));
    CHECK(QFile::exists(light));  // the old one stays for the old theme
  }

  SECTION("the same inputs again reuse the file") {
    {
      QFile file{light};
      REQUIRE(file.open(QIODevice::ReadWrite));
      REQUIRE(file.setFileTime(long_ago, QFileDevice::FileModificationTime));
    }
    root.setProperty("dark", true);
    REQUIRE(mov::test::drive_until(
        [sprite, light] { return sprite->path() != light; }, 5s));
    root.setProperty("dark", false);
    REQUIRE(mov::test::drive_until(
        [sprite, light] { return sprite->path() == light; }, 5s));
    CHECK(QFileInfo{light}.lastModified(QTimeZone::UTC) == long_ago);
  }
}

TEST_CASE("GlyphSprite draws nothing until its inputs are set", "[sprite]") {
  mov::ui::GlyphSprite sprite;
  sprite.setName(QStringLiteral("ndbc"));
  sprite.setGlyph(water_drop);
  // No directory yet.
  CHECK_FALSE(mov::test::drive_until([&sprite] { return sprite.drawn() > 0; },
                                     100ms));
  CHECK(sprite.path().isEmpty());
}

TEST_CASE("GlyphSprite keeps its path when the write fails", "[sprite]") {
  const QTemporaryDir scratch;
  REQUIRE(scratch.isValid());
  const QString blocked = scratch.filePath(QStringLiteral("blocked"));
  {
    QFile file{blocked};
    REQUIRE(file.open(QIODevice::WriteOnly));
  }
  mov::ui::GlyphSprite sprite;
  sprite.setName(QStringLiteral("ndbc"));
  sprite.setGlyph(water_drop);
  sprite.setFontFamily(icon_font);
  sprite.setColor(Qt::white);
  sprite.setPixelSize(13);
  sprite.setDirectory(blocked);
  REQUIRE(mov::test::drive_until([&sprite] { return sprite.drawn() == 1; },
                                 5s));
  // The answer comes back and is logged; the path stays empty.
  CHECK_FALSE(mov::test::drive_until(
      [&sprite] { return not sprite.path().isEmpty(); }, 300ms));
}
