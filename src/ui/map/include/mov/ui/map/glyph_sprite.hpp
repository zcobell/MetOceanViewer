// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QColor>
#include <QFont>
#include <QObject>
#include <QString>
#include <cstdint>

namespace mov::ui {

/// One glyph sprite of the station layers (docs/gui-design.md §5.5), an icon
/// or a letter on a disc, for QML: its inputs are properties bound to Tokens,
/// Icons and the window, and `path` is the PNG file the style's ImageParameter
/// reads.
///
///     GlyphSprite {
///         id: usgsGlyph
///         name: "usgs"; glyph: Icons.water_drop; fontFamily: Icons.fontFamily
///         color: Tokens.textOnAccent; pixelSize: 13; dark: Tokens.dark
///         devicePixelRatio: DevicePixels.ratioOf(map)
///         directory: appState.mapSettings.spriteDirectory
///     }
///     ImageParameter { styleId: "glyph-usgs"; source: usgsGlyph.path }
///
/// **An image name has the same pixels as long as the style lives, at each
/// size.** A sprite whose colors follow the theme needs an image for each
/// theme, both in the style from the start, and the layer names the one it
/// shows (StationMapStyle.qml's letters). The providers' glyphs do with one,
/// because their color is the same in both themes (test_tokens). The reason,
/// from MapLibre Native's source (c3485f3a): its atlas finds an image's place
/// by name and size, and uploads pixels only for the first tile that holds the
/// place. An image replaced under its name is repaired by a patch, but only
/// through a tile that is drawn and older than the change, so a tile laid out
/// after it can keep the old pixels while one that is not drawn holds the
/// place. Seen once, a letter in the other theme's colors (docs/chart-design.md
/// §7.3); not proven.
///
/// A change of any input draws the sprite again, once per event-loop turn
/// whatever the number of changes: on the GUI thread (render_glyph), then
/// store_sprite on the global pool, whose answer comes back to this object
/// on the GUI thread (then(this, ...); nothing is attached after it,
/// docs/gui-design.md §3.4 rule 3). Every drawing, even one whose inputs
/// cannot be drawn, makes the answers to older ones stale, and those are
/// dropped: `path` only ever moves to the sprite of the latest inputs, and
/// keeps the last sprite written while the latest inputs cannot be drawn or
/// written (each such failure is logged). The file is
/// `<name>-<ratio>-<theme>-<hash>.png` (store_sprite: reused when valid,
/// older ones of the stem deleted). `pathDevicePixelRatio` is the ratio
/// the sprite at `path` was drawn at, which its layer's icon-size divides
/// by: it changes with `path`, never ahead of it.
///
/// GUI thread. Registered for QML by ui as `GlyphSprite`
/// (src/ui/qml_types/map_types.hpp). Not final: QML's registration derives
/// from it.
class GlyphSprite : public QObject {
  Q_OBJECT
  /// The sprite's name in its file name ("usgs").
  Q_PROPERTY(QString name READ name WRITE setName NOTIFY inputsChanged FINAL)
  Q_PROPERTY(QString glyph READ glyph WRITE setGlyph NOTIFY inputsChanged FINAL)
  Q_PROPERTY(QString fontFamily READ fontFamily WRITE setFontFamily NOTIFY
                 inputsChanged FINAL)
  Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY inputsChanged FINAL)
  /// The font's weight, a QFont::Weight (Tokens.weightSemiBold).
  Q_PROPERTY(int weight READ weight WRITE setWeight NOTIFY inputsChanged FINAL)
  /// A disc under the glyph (GlyphDisc) in discColor; none, whatever the
  /// next three say, while discColor is not set.
  Q_PROPERTY(QColor discColor READ discColor WRITE setDiscColor NOTIFY
                 inputsChanged FINAL)
  Q_PROPERTY(QColor outlineColor READ outlineColor WRITE setOutlineColor NOTIFY
                 inputsChanged FINAL)
  Q_PROPERTY(double outlineWidth READ outlineWidth WRITE setOutlineWidth NOTIFY
                 inputsChanged FINAL)
  Q_PROPERTY(double glyphSize READ glyphSize WRITE setGlyphSize NOTIFY
                 inputsChanged FINAL)
  /// The side in logical px.
  Q_PROPERTY(double pixelSize READ pixelSize WRITE setPixelSize NOTIFY
                 inputsChanged FINAL)
  Q_PROPERTY(double devicePixelRatio READ devicePixelRatio WRITE
                 setDevicePixelRatio NOTIFY inputsChanged FINAL)
  /// The theme, in the file name: the color follows it.
  Q_PROPERTY(bool dark READ dark WRITE setDark NOTIFY inputsChanged FINAL)
  /// Where the file is written (MapSettings::spriteDirectory).
  Q_PROPERTY(QString directory READ directory WRITE setDirectory NOTIFY
                 inputsChanged FINAL)
  /// The PNG of the latest inputs; empty until the first is written.
  Q_PROPERTY(QString path READ path NOTIFY pathChanged FINAL)
  /// The device pixel ratio of the sprite at `path`; 0 until the first.
  Q_PROPERTY(double pathDevicePixelRatio READ pathDevicePixelRatio NOTIFY
                 pathChanged FINAL)

 public:
  explicit GlyphSprite(QObject* parent = nullptr);
  GlyphSprite(const GlyphSprite&) = delete;
  GlyphSprite& operator=(const GlyphSprite&) = delete;
  GlyphSprite(GlyphSprite&&) = delete;
  GlyphSprite& operator=(GlyphSprite&&) = delete;
  ~GlyphSprite() override;

  [[nodiscard]] QString name() const { return name_; }
  void setName(const QString& name);
  [[nodiscard]] QString glyph() const { return glyph_; }
  void setGlyph(const QString& glyph);
  [[nodiscard]] QString fontFamily() const { return font_family_; }
  void setFontFamily(const QString& family);
  [[nodiscard]] QColor color() const { return color_; }
  void setColor(const QColor& color);
  [[nodiscard]] int weight() const noexcept { return weight_; }
  void setWeight(int weight);
  [[nodiscard]] QColor discColor() const { return disc_color_; }
  void setDiscColor(const QColor& color);
  [[nodiscard]] QColor outlineColor() const { return outline_color_; }
  void setOutlineColor(const QColor& color);
  [[nodiscard]] double outlineWidth() const noexcept { return outline_width_; }
  void setOutlineWidth(double width);
  [[nodiscard]] double glyphSize() const noexcept { return glyph_size_; }
  void setGlyphSize(double size);
  [[nodiscard]] double pixelSize() const noexcept { return pixel_size_; }
  void setPixelSize(double size);
  [[nodiscard]] double devicePixelRatio() const noexcept { return ratio_; }
  void setDevicePixelRatio(double ratio);
  [[nodiscard]] bool dark() const noexcept { return dark_; }
  void setDark(bool dark);
  [[nodiscard]] QString directory() const { return directory_; }
  void setDirectory(const QString& directory);
  [[nodiscard]] QString path() const { return path_; }
  [[nodiscard]] double pathDevicePixelRatio() const noexcept {
    return path_ratio_;
  }

  /// Since construction (for tests): how many sprites were drawn, how many
  /// answers of the pool arrived, and how many of those were dropped as
  /// stale.
  [[nodiscard]] int drawn() const noexcept { return drawn_; }
  [[nodiscard]] int answered() const noexcept { return answered_; }
  [[nodiscard]] int stale_dropped() const noexcept { return stale_dropped_; }

 Q_SIGNALS:
  void inputsChanged();
  void pathChanged();

 private:
  /// Asks for one draw at the next event-loop turn.
  void schedule();
  /// Draws the sprite for the current inputs and stores it on the pool.
  void draw();

  QString name_;
  QString glyph_;
  QString font_family_;
  QColor color_;
  int weight_ = QFont::Normal;
  QColor disc_color_;
  QColor outline_color_;
  double outline_width_ = 0;
  double glyph_size_ = 0;
  double pixel_size_ = 0;
  double ratio_ = 1;
  bool dark_ = false;
  QString directory_;
  QString path_;
  double path_ratio_ = 0;
  bool scheduled_ = false;
  std::uint64_t generation_ = 0;
  int drawn_ = 0;
  int answered_ = 0;
  int stale_dropped_ = 0;
};

}  // namespace mov::ui
