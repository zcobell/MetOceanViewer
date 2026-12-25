// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/map/glyph_sprite.hpp"

#include <QColor>
#include <QFont>
#include <QImage>
#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>
#include <QtLogging>
#include <cstdint>
#include <expected>
#include <optional>
#include <utility>

#include "mov/ui/map/sprite_file.hpp"

namespace mov::ui {

namespace {

/// Sets `member` to `value`; whether it changed.
template <class T, class U>
[[nodiscard]] bool assign(T& member, const U& value) {
  if (member == value) {
    return false;
  }
  member = value;
  return true;
}

}  // namespace

GlyphSprite::GlyphSprite(QObject* parent) : QObject{parent} {}

GlyphSprite::~GlyphSprite() = default;

void GlyphSprite::setName(const QString& name) {
  if (assign(name_, name)) {
    schedule();
  }
}

void GlyphSprite::setGlyph(const QString& glyph) {
  if (assign(glyph_, glyph)) {
    schedule();
  }
}

void GlyphSprite::setFontFamily(const QString& family) {
  if (assign(font_family_, family)) {
    schedule();
  }
}

void GlyphSprite::setColor(const QColor& color) {
  if (assign(color_, color)) {
    schedule();
  }
}

void GlyphSprite::setWeight(int weight) {
  if (assign(weight_, weight)) {
    schedule();
  }
}

void GlyphSprite::setDiscColor(const QColor& color) {
  if (assign(disc_color_, color)) {
    schedule();
  }
}

void GlyphSprite::setOutlineColor(const QColor& color) {
  if (assign(outline_color_, color)) {
    schedule();
  }
}

void GlyphSprite::setOutlineWidth(double width) {
  if (assign(outline_width_, width)) {
    schedule();
  }
}

void GlyphSprite::setGlyphSize(double size) {
  if (assign(glyph_size_, size)) {
    schedule();
  }
}

void GlyphSprite::setPixelSize(double size) {
  if (assign(pixel_size_, size)) {
    schedule();
  }
}

void GlyphSprite::setDevicePixelRatio(double ratio) {
  if (assign(ratio_, ratio)) {
    schedule();
  }
}

void GlyphSprite::setDark(bool dark) {
  if (assign(dark_, dark)) {
    schedule();
  }
}

void GlyphSprite::setDirectory(const QString& directory) {
  if (assign(directory_, directory)) {
    schedule();
  }
}

void GlyphSprite::schedule() {
  Q_EMIT inputsChanged();
  if (scheduled_) {
    return;
  }
  scheduled_ = true;
  // After the bindings that set several inputs at once have all run.
  QMetaObject::invokeMethod(this, &GlyphSprite::draw, Qt::QueuedConnection);
}

void GlyphSprite::draw() {
  scheduled_ = false;
  // First: an answer to an older drawing is stale even when this one draws
  // nothing.
  const std::uint64_t generation = ++generation_;
  if (name_.isEmpty() or glyph_.isEmpty() or directory_.isEmpty()) {
    return;  // not all set yet
  }
  QImage image = render_glyph(GlyphSpec{
      .glyph = glyph_,
      .font_family = font_family_,
      .weight = static_cast<QFont::Weight>(weight_),
      .color = color_,
      .pixel_size = pixel_size_,
      .device_pixel_ratio = ratio_,
      .disc = disc_color_.isValid()
                  ? std::optional{GlyphDisc{.fill = disc_color_,
                                            .outline = outline_color_,
                                            .outline_width = outline_width_,
                                            .glyph_size = glyph_size_}}
                  : std::nullopt});
  if (image.isNull()) {
    qWarning("map sprite %s: no image at size %g, pixel ratio %g",
             qUtf8Printable(name_), pixel_size_, ratio_);
    return;
  }
  ++drawn_;
  const QString stem =
      QStringLiteral("%1-%2-%3")
          .arg(name_, QString::number(ratio_),
               dark_ ? QStringLiteral("dark") : QStringLiteral("light"));
  // Values only cross to the pool: the image, the directory, the stem.
  QtConcurrent::run(
      QThreadPool::globalInstance(),
      [image = std::move(image), directory = directory_, stem]() noexcept {
        return store_sprite(image, directory, stem);
      })
      .then(this, [this, generation, ratio = ratio_](
                      std::expected<QString, SpriteWriteError> stored) {
        ++answered_;
        if (generation != generation_) {
          ++stale_dropped_;
          return;
        }
        if (not stored) {
          qWarning("map sprite %s: %s: %s", qUtf8Printable(name_),
                   qUtf8Printable(stored.error().path),
                   qUtf8Printable(stored.error().reason));
          return;
        }
        // The ratio is in the stem, so a new ratio is a new path.
        path_ratio_ = ratio;
        if (assign(path_, *stored)) {
          Q_EMIT pathChanged();
        }
      });
}

}  // namespace mov::ui
