// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/map/sprite_file.hpp"

#include <QByteArray>
#include <QByteArrayView>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontMetricsF>
#include <QIODevice>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>
#include <QPen>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QRectF>
#include <QSaveFile>
#include <QSize>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <expected>
#include <filesystem>
#include <system_error>

namespace mov::ui {

namespace {

/// The device pixels of `image` with any opacity; empty when none has.
[[nodiscard]] QRect ink_of(const QImage& image) {
  int left = image.width();
  int right = -1;
  int top = image.height();
  int bottom = -1;
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      if (qAlpha(image.pixel(x, y)) > 0) {
        left = std::min(left, x);
        right = std::max(right, x);
        top = std::min(top, y);
        bottom = std::max(bottom, y);
      }
    }
  }
  return right < left ? QRect{}
                      : QRect{QPoint{left, top}, QPoint{right, bottom}};
}

/// `spec`'s glyph in `font`, drawn on an image of `side` device pixels with
/// its text origin at `origin` (logical pixels), over `disc`, or over nothing
/// when that is null.
[[nodiscard]] QImage drawn(const GlyphSpec& spec, const QFont& font, int side,
                           QPointF origin, const GlyphDisc* disc) {
  QImage image{side, side, QImage::Format_ARGB32_Premultiplied};
  if (image.isNull()) {
    return {};
  }
  image.setDevicePixelRatio(spec.device_pixel_ratio);
  image.fill(Qt::transparent);
  QPainter painter{&image};
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setRenderHint(QPainter::TextAntialiasing);
  if (disc != nullptr) {
    const double logical_side = side / spec.device_pixel_ratio;
    // A stroke lies half on each side of its path.
    const double radius = (spec.pixel_size - disc->outline_width) / 2;
    painter.setPen(disc->outline_width > 0
                       ? QPen{disc->outline, disc->outline_width}
                       : QPen{Qt::NoPen});
    painter.setBrush(disc->fill);
    painter.drawEllipse(QPointF{logical_side / 2, logical_side / 2}, radius,
                        radius);
  }
  painter.setFont(font);
  painter.setPen(spec.color);
  painter.drawText(origin, spec.glyph);
  return image;
}

}  // namespace

QImage render_glyph(const GlyphSpec& spec) {
  const auto positive = [](double x) { return std::isfinite(x) and x > 0; };
  if (not positive(spec.pixel_size) or not positive(spec.device_pixel_ratio)) {
    return {};
  }
  const double device_side =
      std::ceil(spec.pixel_size * spec.device_pixel_ratio);
  if (not(device_side <= max_sprite_side)) {  // and not inf
    return {};
  }
  const int side = static_cast<int>(device_side);
  const GlyphDisc* const disc = spec.disc ? &*spec.disc : nullptr;
  const double glyph_size =
      disc != nullptr ? disc->glyph_size : spec.pixel_size;
  if (not positive(glyph_size)) {
    return {};
  }

  QFont font{spec.font_family};
  font.setPixelSize(static_cast<int>(std::lround(glyph_size)));
  font.setWeight(spec.weight);
  font.setVariableAxis(QFont::Tag{"FILL"}, 1);
  // The optical size follows the pixel size, as the Icon control's does,
  // within the font's 20 to 48.
  constexpr double opsz_min = 20;
  font.setVariableAxis(QFont::Tag{"opsz"},
                       static_cast<float>(std::max(opsz_min, glyph_size)));
  // Centered on the glyph's ink, not its advance and line box, which an icon
  // font does not fill evenly. The font's tight bounds place it first; the
  // ink as drawn then corrects that, as the bounds are the default
  // instance's on some platforms (CoreText: the ink stood two device
  // pixels off center on macOS) and ignore the rasterizer's rounding.
  const QFontMetricsF metrics{font};
  const QRectF bounds = metrics.tightBoundingRect(spec.glyph);
  // The center of the image in logical px: side / ratio, which ceil() may
  // make a little more than pixel_size.
  const double logical_side = side / spec.device_pixel_ratio;
  const QPointF centre{logical_side / 2, logical_side / 2};
  const QPointF origin = centre - bounds.center();

  // A trial on twice the side, the glyph in its middle, so ink the bounds
  // misplace is not cut off.
  const QPointF margin{logical_side / 2, logical_side / 2};
  const QImage trial = drawn(spec, font, 2 * side, origin + margin, nullptr);
  if (trial.isNull()) {
    return {};
  }
  const QRect ink = ink_of(trial);
  if (ink.isNull()) {
    return drawn(spec, font, side, origin, disc);
  }
  // Where the ink's center is, against the trial's center (side device px).
  const QPointF ink_centre{(ink.left() + ink.right() + 1) / 2.0,
                           (ink.top() + ink.bottom() + 1) / 2.0};
  const QPointF off_centre =
      (QPointF{static_cast<double>(side), static_cast<double>(side)} -
       ink_centre) /
      spec.device_pixel_ratio;
  return drawn(spec, font, side, origin + off_centre, disc);
}

QString sprite_file_name(const QImage& image, const QString& stem) {
  const QImage pixels =
      image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
  QCryptographicHash hash{QCryptographicHash::Sha256};
  {
    QByteArray header;
    QDataStream out{&header, QIODevice::WriteOnly};
    out << pixels.width() << pixels.height() << pixels.devicePixelRatio();
    hash.addData(header);
  }
  for (int y = 0; y < pixels.height(); ++y) {
    // The row's pixels, not its padding.
    hash.addData(QByteArrayView{pixels.constScanLine(y),
                                static_cast<qsizetype>(pixels.width()) * 4});
  }
  constexpr qsizetype hash_digits = 16;
  // resultView, not result(): the same digest, and no reading of a QFuture
  // for the no_blocking_calls gate to suspect.
  const QByteArray digest = hash.resultView().toByteArray().toHex();
  return QStringLiteral("%1-%2.png")
      .arg(stem, QString::fromLatin1(digest.left(hash_digits)));
}

namespace {

/// Whether `path` decodes to an image of `size` device px.
[[nodiscard]] bool holds_image_of(const QString& path, QSize size) {
  QImageReader reader{path};
  const QImage existing = reader.read();
  return not existing.isNull() and existing.size() == size;
}

/// Makes `directory` and those above it. True when it is there, whoever made
/// it: sprites are stored side by side, all of them in a first start's missing
/// directory. Not QDir::mkpath, which on Windows fails when another thread
/// makes one of several missing directories first.
[[nodiscard]] bool made_directory(const QString& directory) {
  const std::filesystem::path path =
      QFileInfo{directory}.filesystemAbsoluteFilePath();
  std::error_code error;
  std::filesystem::create_directories(path, error);
  return std::filesystem::is_directory(path, error);
}

/// Deletes the other files of `stem` in `directory`: older renderings
/// (`<stem>-<hash>.png`) and QSaveFile temporaries (`<stem>-<hash>.png.*`).
/// Best effort: a file that cannot be deleted stays.
void remove_others(const QString& directory, const QString& stem,
                   const QString& keep) {
  const QDir dir{directory};
  const QStringList others =
      dir.entryList({stem + QStringLiteral("-*.png*")}, QDir::Files);
  for (const QString& name : others) {
    if (name != keep) {
      QFile::remove(dir.filePath(name));
    }
  }
}

}  // namespace

std::expected<QString, SpriteWriteError> store_sprite(const QImage& image,
                                                      const QString& directory,
                                                      const QString& stem) {
  if (image.isNull()) {
    return std::unexpected{SpriteWriteError{
        .path = directory, .reason = QStringLiteral("no image to store")}};
  }
  if (not made_directory(directory)) {
    return std::unexpected{SpriteWriteError{
        .path = directory,
        .reason = QStringLiteral("cannot create the directory")}};
  }
  const QString name = sprite_file_name(image, stem);
  QString path = QDir{directory}.filePath(name);
  // Content-addressed: a file of this name holds these pixels, unless it
  // is damaged.
  if (not(QFileInfo::exists(path) and holds_image_of(path, image.size()))) {
    QSaveFile file{path};
    QImageWriter writer{&file, "PNG"};
    const bool written = file.open(QIODevice::WriteOnly) and
                         writer.write(image) and file.commit();
    if (not written and not holds_image_of(path, image.size())) {
      const QString reason = writer.error() != QImageWriter::UnknownError
                                 ? writer.errorString()
                                 : file.errorString();
      return std::unexpected{SpriteWriteError{.path = path, .reason = reason}};
    }
  }
  remove_others(directory, stem, name);
  return path;
}

}  // namespace mov::ui
