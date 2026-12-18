// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/map/sprite_atlas.hpp"

#include <QByteArray>
#include <QByteArrayView>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QFontMetricsF>
#include <QIODevice>
#include <QImage>
#include <QPainter>
#include <QPointF>
#include <QRectF>
#include <QSaveFile>
#include <QString>
#include <algorithm>
#include <cmath>
#include <expected>

namespace mov::ui {

QImage render_glyph(const GlyphSpec& spec) {
  if (not(spec.pixel_size > 0) or not(spec.device_pixel_ratio > 0)) {
    return {};
  }
  const int side =
      static_cast<int>(std::ceil(spec.pixel_size * spec.device_pixel_ratio));
  QImage image{side, side, QImage::Format_ARGB32_Premultiplied};
  if (image.isNull()) {
    return {};
  }
  image.setDevicePixelRatio(spec.device_pixel_ratio);
  image.fill(Qt::transparent);

  QFont font{spec.font_family};
  font.setPixelSize(static_cast<int>(std::lround(spec.pixel_size)));
  font.setVariableAxis(QFont::Tag{"FILL"}, 1);
  // The optical size follows the pixel size, as the Icon control's does,
  // within the font's 20 to 48.
  constexpr double opsz_min = 20;
  font.setVariableAxis(QFont::Tag{"opsz"},
                       static_cast<float>(std::max(opsz_min, spec.pixel_size)));
  // Centred on the glyph's ink, not its advance and line box, which an icon
  // font does not fill evenly.
  const QFontMetricsF metrics{font};
  const QRectF ink = metrics.tightBoundingRect(spec.glyph);
  const QPointF centre{spec.pixel_size / 2, spec.pixel_size / 2};
  const QPointF origin = centre - ink.center();

  QPainter painter{&image};
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setRenderHint(QPainter::TextAntialiasing);
  painter.setFont(font);
  painter.setPen(spec.color);
  painter.drawText(origin, spec.glyph);
  return image;
}

QString sprite_file_name(const QImage& image, const QString& stem) {
  QCryptographicHash hash{QCryptographicHash::Sha256};
  {
    QByteArray header;
    QDataStream out{&header, QIODevice::WriteOnly};
    out << image.width() << image.height() << image.devicePixelRatio()
        << static_cast<qint32>(image.format());
    hash.addData(header);
  }
  const QImage pixels =
      image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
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

std::expected<QString, SpriteWriteError> store_sprite(const QImage& image,
                                                      const QString& directory,
                                                      const QString& stem) {
  if (image.isNull()) {
    return std::unexpected{SpriteWriteError{
        .path = directory, .reason = QStringLiteral("no image to store")}};
  }
  if (not QDir{}.mkpath(directory)) {
    return std::unexpected{SpriteWriteError{
        .path = directory,
        .reason = QStringLiteral("cannot create the directory")}};
  }
  const QString path = QDir{directory}.filePath(sprite_file_name(image, stem));
  if (QFileInfo::exists(path)) {
    return path;  // content-addressed: these pixels
  }
  QSaveFile file{path};
  if (not file.open(QIODevice::WriteOnly) or not image.save(&file, "PNG") or
      not file.commit()) {
    return std::unexpected{
        SpriteWriteError{.path = path, .reason = file.errorString()}};
  }
  return path;
}

}  // namespace mov::ui
