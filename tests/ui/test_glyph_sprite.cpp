// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The station sprites (docs/gui-design.md §5.5): render_glyph's image,
// store_sprite's content-addressed files, and GlyphSprite in QML at the
// window's pixel ratio. tests/ui/CMakeLists.txt runs the "[sprite]" cases
// a second time with QT_SCALE_FACTOR=2 (mov_ui_quick_tests_dpr2): the
// files of a ratio-2 screen.

#include <QByteArray>
#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QFont>
#include <QImage>
#include <QObject>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QString>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QTimeZone>
#include <QVariant>
#include <QVariantMap>
#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <limits>
#include <memory>
#include <ranges>
#include <thread>
#include <utility>

#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/ui/map/glyph_sprite.hpp"
#include "mov/ui/map/sprite_file.hpp"

namespace {

using namespace std::chrono_literals;

/// For an answer from the pool: a sprite is synced to its disk (QSaveFile),
/// which can take seconds while other jobs write, and PoolHold's spinning
/// threads can use up a container's share of the processor. Reached only by a
/// failure.
constexpr std::chrono::milliseconds patience = 30s;

const QString icon_font = QStringLiteral("Material Symbols Rounded");
const QString water_drop = QStringLiteral("");

[[nodiscard]] mov::ui::GlyphSpec spec(double ratio, QColor color = Qt::white) {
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

[[nodiscard]] bool pool_idle() {
  return QThreadPool::globalInstance()->activeThreadCount() == 0;
}

/// For the destructors below: drives the event loop until the global pool
/// is idle, or patience ends. Should driving throw, a destructor cannot report
/// it, and the pool's tasks would outlive what the test is tearing down:
/// stop the run.
void drain_pool() noexcept {
  try {
    (void)mov::test::drive_until(pool_idle, patience);
  } catch (...) {
    std::terminate();
  }
}

/// Drives the event loop until the global pool is idle when it goes out of
/// scope: declared after a scratch directory, it keeps a store_sprite still
/// running from writing into (or recreating) the directory once it is gone.
struct PoolDrain {
  PoolDrain() = default;
  PoolDrain(const PoolDrain&) = delete;
  PoolDrain& operator=(const PoolDrain&) = delete;
  PoolDrain(PoolDrain&&) = delete;
  PoolDrain& operator=(PoolDrain&&) = delete;
  ~PoolDrain() { drain_pool(); }
};

/// Occupies every thread of the global pool while it lives, so that work
/// started meanwhile waits in the pool's queue: one task per thread that
/// spins (yielding) until released, for the few event-loop turns a test
/// holds it. (QThreadPool::reserveThread does not hold the pool: it still
/// starts work when only reserved threads are active.)
class PoolHold {
 public:
  PoolHold() {
    QThreadPool& pool = *QThreadPool::globalInstance();
    const int threads = pool.maxThreadCount();
    for (int i = 0; i < threads; ++i) {
      pool.start([this] {
        started_.fetch_add(1);
        while (not released_.load()) {
          std::this_thread::yield();
        }
      });
    }
    REQUIRE(mov::test::drive_until(
        [this, threads] { return started_.load() == threads; }, patience));
  }
  PoolHold(const PoolHold&) = delete;
  PoolHold& operator=(const PoolHold&) = delete;
  PoolHold(PoolHold&&) = delete;
  PoolHold& operator=(PoolHold&&) = delete;
  ~PoolHold() {
    release();
    drain_pool();
  }

  void release() { released_.store(true); }

 private:
  std::atomic<int> started_{0};
  std::atomic<bool> released_{false};
};

/// A GlyphSprite with every input set, writing to `directory`.
void set_inputs(mov::ui::GlyphSprite& sprite, const QString& directory) {
  sprite.setName(QStringLiteral("ndbc"));
  sprite.setGlyph(water_drop);
  sprite.setFontFamily(icon_font);
  sprite.setColor(Qt::white);
  sprite.setPixelSize(13);
  sprite.setDirectory(directory);
}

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

TEST_CASE("render_glyph refuses a size that is not finite or too large",
          "[sprite]") {
  const double size = GENERATE(std::numeric_limits<double>::infinity(),
                               std::numeric_limits<double>::quiet_NaN(),
                               mov::ui::max_sprite_side + 1.0, 1e300);
  mov::ui::GlyphSpec huge = spec(1.0);
  huge.pixel_size = size;
  CHECK(mov::ui::render_glyph(huge).isNull());
  mov::ui::GlyphSpec infinite_ratio = spec(1.0);
  infinite_ratio.device_pixel_ratio = size;
  CHECK(mov::ui::render_glyph(infinite_ratio).isNull());
}

TEST_CASE("render_glyph centres the glyph in the image's logical square",
          "[sprite]") {
  // 13 × 1.25 = 16.25 px, drawn on 17: the centre is 8.5 device px, not
  // 13 / 2 logical px (8.125).
  const QImage image = mov::ui::render_glyph(spec(1.25));
  REQUIRE(image.width() == 17);
  int left = image.width();
  int right = -1;
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      if (image.pixelColor(x, y).alpha() > 0) {
        left = std::min(left, x);
        right = std::max(right, x);
      }
    }
  }
  REQUIRE(right >= left);
  // The ink's margins differ by at most one pixel.
  CHECK(std::abs(left - (image.width() - 1 - right)) <= 1);
}

// The letter of a compared station (docs/chart-design.md §7.3).
TEST_CASE("render_glyph draws a letter on an outlined disc", "[sprite]") {
  const double ratio = GENERATE(1.0, 1.25, 2.0);
  const mov::ui::GlyphSpec badge{
      .glyph = QStringLiteral("A"),
      .font_family = QStringLiteral("Inter"),
      .weight = QFont::DemiBold,
      .color = Qt::white,
      .pixel_size = 18,
      .device_pixel_ratio = ratio,
      .disc = mov::ui::GlyphDisc{.fill = Qt::red,
                                 .outline = Qt::black,
                                 .outline_width = 1.5,
                                 .glyph_size = 11}};
  const QImage image = mov::ui::render_glyph(badge);
  const int side = static_cast<int>(std::ceil(18 * ratio));
  REQUIRE(image.width() == side);
  REQUIRE(image.height() == side);
  const auto at = [&](double x, double y) {
    return image.pixelColor(static_cast<int>(x * ratio),
                            static_cast<int>(y * ratio));
  };
  // The corners are clear, the edge the outline's, the disc inside it red.
  CHECK(at(0.5, 0.5).alpha() == 0);
  CHECK(at(17.4, 17.4).alpha() == 0);
  for (const auto& [x, y] : {std::pair{0.9, 9.0}, std::pair{17.0, 9.0},
                             std::pair{9.0, 0.9}, std::pair{9.0, 17.0}}) {
    INFO("the outline at " << x << ", " << y);
    CHECK(at(x, y).alpha() > 150);
    CHECK(at(x, y).red() < 100);
  }
  CHECK(at(3, 9) == QColor{Qt::red});
  CHECK(at(15, 9) == QColor{Qt::red});
  // The letter in the middle of it: its white, and no more than its size.
  int left = side;
  int right = -1;
  int white = 0;
  for (int y = 0; y < side; ++y) {
    for (int x = 0; x < side; ++x) {
      if (image.pixelColor(x, y).green() > 128) {
        left = std::min(left, x);
        right = std::max(right, x);
        ++white;
      }
    }
  }
  CHECK(white >= 12 * ratio * ratio);
  CHECK(right - left + 1 <= 11 * ratio);
  CHECK(std::abs(left - (side - 1 - right)) <= 1);

  // Another letter is another image.
  mov::ui::GlyphSpec other = badge;
  other.glyph = QStringLiteral("B");
  CHECK(mov::ui::render_glyph(other) != image);
  // A letter with no size draws nothing.
  mov::ui::GlyphSpec no_size = badge;
  no_size.disc = mov::ui::GlyphDisc{.fill = Qt::red, .outline = Qt::black};
  CHECK(mov::ui::render_glyph(no_size).isNull());
}

TEST_CASE("GlyphSprite draws a disc once it has a color", "[sprite]") {
  const QTemporaryDir scratch;
  REQUIRE(scratch.isValid());
  const PoolDrain drain;
  mov::ui::GlyphSprite sprite;
  sprite.setName(QStringLiteral("compare-A"));
  sprite.setGlyph(QStringLiteral("A"));
  sprite.setFontFamily(QStringLiteral("Inter"));
  sprite.setWeight(QFont::DemiBold);
  sprite.setColor(Qt::white);
  sprite.setPixelSize(18);
  sprite.setGlyphSize(11);
  sprite.setOutlineColor(Qt::black);
  sprite.setOutlineWidth(1.5);
  sprite.setDirectory(scratch.path());
  const auto shown = [&sprite] { return QImage{sprite.path()}; };
  REQUIRE(mov::test::drive_until(
      [&sprite] { return not sprite.path().isEmpty(); }, patience));
  CHECK(shown().pixelColor(3, 9).alpha() == 0);

  const QString plain = sprite.path();
  sprite.setDiscColor(Qt::red);
  REQUIRE(mov::test::drive_until(
      [&sprite, &plain] { return sprite.path() != plain; }, patience));
  CHECK(shown().pixelColor(3, 9) == QColor{Qt::red});
  CHECK(shown().pixelColor(9, 0).red() < 100);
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
  // The same pixels in another format: the same name.
  CHECK(mov::ui::sprite_file_name(white.convertToFormat(QImage::Format_ARGB32),
                                  "usgs-1-light") == name);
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

TEST_CASE("store_sprite writes a damaged file again", "[sprite]") {
  const QTemporaryDir scratch;
  REQUIRE(scratch.isValid());
  const QImage image = mov::ui::render_glyph(spec(1.0));
  const QString path = QDir{scratch.path()}.filePath(
      mov::ui::sprite_file_name(image, "usgs-1-light"));
  const QByteArray garbage = GENERATE(QByteArray{"not a PNG"}, QByteArray{});
  {
    QFile file{path};
    REQUIRE(file.open(QIODevice::WriteOnly));
    REQUIRE(file.write(garbage) == garbage.size());
  }
  const auto stored =
      mov::ui::store_sprite(image, scratch.path(), "usgs-1-light");
  REQUIRE(stored.has_value());
  CHECK(*stored == path);
  const QImage read{path};
  REQUIRE_FALSE(read.isNull());
  CHECK(read.size() == image.size());
}

TEST_CASE("store_sprite deletes older renderings of its stem", "[sprite]") {
  const QTemporaryDir scratch;
  REQUIRE(scratch.isValid());
  const QDir dir{scratch.path()};
  const auto old = mov::ui::store_sprite(
      mov::ui::render_glyph(spec(1.0, QColor{0x12, 0xab, 0x34})),
      scratch.path(), "usgs-1-light");
  REQUIRE(old.has_value());
  const auto other_stem = mov::ui::store_sprite(
      mov::ui::render_glyph(spec(1.0)), scratch.path(), "usgs-1-dark");
  REQUIRE(other_stem.has_value());
  // A temporary file a killed write left.
  const QString stray =
      dir.filePath(QStringLiteral("usgs-1-light-0.png.Ab12Cd"));
  {
    QFile file{stray};
    REQUIRE(file.open(QIODevice::WriteOnly));
  }
  // An unrelated file with a similar name.
  const QString unrelated =
      dir.filePath(QStringLiteral("usgs-1-lightning.txt"));
  {
    QFile file{unrelated};
    REQUIRE(file.open(QIODevice::WriteOnly));
  }

  const auto current = mov::ui::store_sprite(mov::ui::render_glyph(spec(1.0)),
                                             scratch.path(), "usgs-1-light");
  REQUIRE(current.has_value());
  CHECK(*current != *old);
  CHECK(QFile::exists(*current));
  CHECK_FALSE(QFile::exists(*old));
  CHECK_FALSE(QFile::exists(stray));
  CHECK(QFile::exists(*other_stem));
  CHECK(QFile::exists(unrelated));
}

TEST_CASE("store_sprite makes a missing directory from many threads at once",
          "[sprite]") {
  // As at a first start, which stores every sprite of the map. On Windows
  // QDir::mkpath fails here for the threads that come second.
  constexpr int threads = 8;
  constexpr int rounds = 40;
  const QImage image = mov::ui::render_glyph(spec(1.0));
  std::atomic<int> failed = 0;
  for (int round = 0; round < rounds; ++round) {
    const QTemporaryDir scratch;
    REQUIRE(scratch.isValid());
    const QString directory = scratch.filePath(QStringLiteral("a/b/c/sprites"));
    std::atomic<int> answered = 0;
    // Last, so that its end waits for what uses the others.
    QThreadPool pool;
    pool.setMaxThreadCount(threads);
    std::ranges::for_each(std::views::iota(0, threads), [&](int i) {
      pool.start([&, i] {
        failed += static_cast<int>(
            not mov::ui::store_sprite(image, directory,
                                      QStringLiteral("letter%1").arg(i))
                    .has_value());
        ++answered;
      });
    });
    REQUIRE(
        mov::test::drive_until([&] { return answered == threads; }, patience));
  }
  CHECK(failed == 0);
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

TEST_CASE("GlyphSprite writes the sprite of the window's ratio and theme",
          "[sprite]") {
  const QTemporaryDir scratch;
  REQUIRE(scratch.isValid());
  const PoolDrain drain;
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
        devicePixelRatio: DevicePixels.ratioOf(probe)
        directory: probe.directory
    }

    width: 40
    height: 40
}
)",
      {{QStringLiteral("directory"), scratch.path()}}));
  REQUIRE(harness.show());
  auto* sprite = qvariant_cast<mov::ui::GlyphSprite*>(root.property("sprite"));
  REQUIRE(sprite != nullptr);

  const double ratio = harness.window().devicePixelRatio();
  CHECK(ratio == expected_ratio());
  REQUIRE(mov::test::drive_until(
      [sprite, ratio] {
        return sprite->devicePixelRatio() == ratio and
               not sprite->path().isEmpty() and
               sprite->path().contains(QStringLiteral("-%1-").arg(ratio));
      },
      patience));
  const QString light = sprite->path();
  const QString stem = QStringLiteral("usgs-%1-light-").arg(ratio);
  CHECK(QFileInfo{light}.fileName().startsWith(stem));
  CHECK(QImage{light}.width() == static_cast<int>(13 * ratio));
  CHECK(sprite->pathDevicePixelRatio() == ratio);

  SECTION("a theme switch draws once, whatever the number of inputs") {
    const int drawn = sprite->drawn();
    root.setProperty("dark", true);
    root.setProperty("tint", QColor{0x0b, 0x1a, 0x2b});
    REQUIRE(mov::test::drive_until(
        [sprite, light] { return sprite->path() != light; }, patience));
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
        [sprite, light] { return sprite->path() != light; }, patience));
    root.setProperty("dark", false);
    REQUIRE(mov::test::drive_until(
        [sprite, light] { return sprite->path() == light; }, patience));
    CHECK(QFileInfo{light}.lastModified(QTimeZone::UTC) == long_ago);
  }
}

TEST_CASE("GlyphSprite draws nothing until its inputs are set", "[sprite]") {
  mov::ui::GlyphSprite sprite;
  sprite.setName(QStringLiteral("ndbc"));
  sprite.setGlyph(water_drop);
  // No directory yet.
  CHECK_FALSE(
      mov::test::drive_until([&sprite] { return sprite.drawn() > 0; }, 100ms));
  CHECK(sprite.path().isEmpty());
}

TEST_CASE("GlyphSprite keeps its path when the write fails", "[sprite]") {
  const QTemporaryDir scratch;
  REQUIRE(scratch.isValid());
  const PoolDrain drain;
  const QString blocked = scratch.filePath(QStringLiteral("blocked"));
  {
    QFile file{blocked};
    REQUIRE(file.open(QIODevice::WriteOnly));
  }
  mov::ui::GlyphSprite sprite;
  set_inputs(sprite, blocked);
  REQUIRE(mov::test::drive_until([&sprite] { return sprite.drawn() == 1; },
                                 patience));
  // The answer comes back and is logged; the path stays empty.
  CHECK_FALSE(mov::test::drive_until(
      [&sprite] { return not sprite.path().isEmpty(); }, 300ms));
}

TEST_CASE("GlyphSprite drops the answers to older drawings", "[sprite]") {
  const QTemporaryDir scratch;
  REQUIRE(scratch.isValid());
  const PoolDrain drain;
  mov::ui::GlyphSprite sprite;
  set_inputs(sprite, scratch.path());
  REQUIRE(mov::test::drive_until(
      [&sprite] { return not sprite.path().isEmpty(); }, patience));
  const int drawn = sprite.drawn();

  // Three theme changes in three turns, while the pool answers none.
  PoolHold hold;
  for (int i = 1; i <= 3; ++i) {
    sprite.setDark(not sprite.dark());
    REQUIRE(mov::test::drive_until(
        [&sprite, drawn, i] { return sprite.drawn() == drawn + i; }, patience));
  }
  hold.release();
  REQUIRE(mov::test::drive_until(
      [&sprite] { return sprite.answered() == sprite.drawn(); }, patience));
  CHECK(sprite.stale_dropped() == 2);
  CHECK(QFileInfo{sprite.path()}.fileName().startsWith(
      QStringLiteral("ndbc-1-dark-")));
}

TEST_CASE("GlyphSprite drops its inputs' drawing when they cannot be drawn",
          "[sprite]") {
  const QTemporaryDir scratch;
  REQUIRE(scratch.isValid());
  const PoolDrain drain;
  mov::ui::GlyphSprite sprite;
  set_inputs(sprite, scratch.path());
  REQUIRE(mov::test::drive_until(
      [&sprite] { return not sprite.path().isEmpty(); }, patience));
  const QString first = sprite.path();

  // A drawing in flight, then inputs that cannot be drawn: the answer is
  // stale, and the path keeps the last sprite written.
  PoolHold hold;
  sprite.setDark(true);
  REQUIRE(mov::test::drive_until([&sprite] { return sprite.drawn() == 2; },
                                 patience));
  sprite.setPixelSize(0);
  REQUIRE(mov::test::drive_until([&sprite] { return sprite.pixelSize() == 0; },
                                 patience));
  // The queued draw runs at the next turn.
  CHECK_FALSE(mov::test::drive_until([] { return false; }, 50ms));
  hold.release();
  REQUIRE(mov::test::drive_until([&sprite] { return sprite.answered() == 2; },
                                 patience));
  CHECK(sprite.stale_dropped() == 1);
  CHECK(sprite.path() == first);
}

TEST_CASE("GlyphSprite can be destroyed with a write in flight", "[sprite]") {
  const QTemporaryDir scratch;
  REQUIRE(scratch.isValid());
  const PoolDrain drain;
  PoolHold hold;
  auto sprite = std::make_unique<mov::ui::GlyphSprite>();
  set_inputs(*sprite, scratch.path());
  REQUIRE(mov::test::drive_until([&sprite] { return sprite->drawn() == 1; },
                                 patience));
  sprite.reset();
  hold.release();
  // The write runs to its end; its answer finds no object and is dropped
  // (asan-qt checks that nothing reads the destroyed sprite).
  REQUIRE(mov::test::drive_until(pool_idle, patience));
  CHECK(QDir{scratch.path()}.entryList(QDir::Files).size() == 1);
}
