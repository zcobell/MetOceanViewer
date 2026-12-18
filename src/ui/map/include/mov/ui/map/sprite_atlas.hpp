// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QColor>
#include <QImage>
#include <QString>
#include <expected>

/// The station sprites (docs/gui-design.md §5.5): images MapLibre draws as
/// symbols, drawn here and kept as PNG files, because the style's
/// ImageParameter takes a file, not an image.
///
/// A sprite is drawn on the GUI thread (render_glyph) at the screen's
/// pixel ratio, then stored on the pool (store_sprite) under a name made
/// of what it is and a hash of its pixels, so a file of that name already
/// holds the same image and is reused. A change of pixel ratio or theme
/// draws new pixels, hence a new file; nothing is ever rewritten in place.
namespace mov::ui {

/// One glyph of the icon font, as a sprite.
struct GlyphSpec {
  /// The glyph's text: the icon font's codepoint (Icons.water_drop).
  QString glyph;
  /// The icon font (Icons.fontFamily).
  QString font_family;
  QColor color;
  /// The sprite's side in logical px; the glyph fills it, centred on its
  /// ink.
  double pixel_size = 0;
  /// The screen's: the image is pixel_size × ratio device px wide.
  double device_pixel_ratio = 1;
};

/// The glyph, filled (the font's FILL axis at 1), centred on its ink in a
/// transparent square image of pixel_size × device_pixel_ratio px, whose
/// devicePixelRatio is set. A null image when the size or the ratio is not
/// positive, or the image cannot be made. GUI thread.
[[nodiscard]] QImage render_glyph(const GlyphSpec& spec);

/// What store_sprite could not do.
struct SpriteWriteError {
  /// The file or directory it failed on.
  QString path;
  /// Qt's account of the failure.
  QString reason;
};

/// The file name of `image` stored as `stem`: `<stem>-<hash>.png`, the hash
/// the first 16 hexadecimal digits of SHA-256 over the image's size,
/// pixel ratio and pixels.
[[nodiscard]] QString sprite_file_name(const QImage& image,
                                       const QString& stem);

/// Writes `image` as PNG to `directory`/sprite_file_name(image, stem),
/// creating the directory, and returns the file's path. When the file is
/// there already it holds these pixels, and it is reused as it is.
/// Otherwise the PNG goes to a temporary file in the directory that is then
/// renamed into place (QSaveFile), so a reader never sees half a file.
/// Any thread; CPU and disk work: run it on the pool.
[[nodiscard]] std::expected<QString, SpriteWriteError> store_sprite(
    const QImage& image, const QString& directory, const QString& stem);

}  // namespace mov::ui
