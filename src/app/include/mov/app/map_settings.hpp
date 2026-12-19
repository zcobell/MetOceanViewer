// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <filesystem>
#include <optional>

#include "mov/view/basemap.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

/// The map's tile cache in the map's cache directory `cache_dir`: the
/// plugin's `maplibre.cache.directory`.
[[nodiscard]] std::filesystem::path tile_cache_dir(
    const std::filesystem::path& cache_dir);

/// The startup's step for Settings' Clear (docs/gui-design.md §5.1), run as
/// the settings are read, before the map exists: when `settings` mark the
/// tile cache for clearing, removes tile_cache_dir(cache_dir) and returns
/// the settings without the mark, which the settings writer then saves. A
/// removal that fails is logged and keeps the mark, so the next start
/// tries again. A tile cache of a few files, removed before the window
/// exists, like decision 87's read.
[[nodiscard]] view::UserSettings clear_marked_tile_cache(
    view::UserSettings settings, const std::filesystem::path& cache_dir);

class Appearance;
class SettingsStore;

/// What the map is made with and shows over (docs/gui-design.md §5.1,
/// §5.5): the basemap, the tile cache's place and size, and where the
/// station sprites are kept. Main.qml gives the map plugin every basemap's
/// style (styleUrls, one map type each, in view::basemap_table's order) and
/// shows the map type `mapTypeIndex`.
///
/// - The basemap is view::resolve_basemap of the user's `map/basemap`
///   and Appearance::dark: it follows the theme unless the user picked
///   one (decision 61). basemapChanged() is emitted when that answer
///   changes, from either input.
/// - The tile cache's directory and size are read once, here: the plugin
///   takes them when the map is made, so a new size applies at the next
///   start (decision 86).
///
/// GUI thread. Registered for QML by ui as the uncreatable type
/// `MapSettings`. Not final: QML's registration derives from it.
class MapSettings : public QObject {
  Q_OBJECT
  /// Every basemap's MapLibre style, in map-type order.
  Q_PROPERTY(QStringList styleUrls READ styleUrls CONSTANT FINAL)
  /// The map type of the shown basemap: an index into styleUrls and the
  /// plugin's supportedMapTypes.
  Q_PROPERTY(int mapTypeIndex READ mapTypeIndex NOTIFY basemapChanged FINAL)
  /// The shown basemap's attribution, plain text.
  Q_PROPERTY(QString attribution READ attribution NOTIFY basemapChanged FINAL)
  /// The plugin's `maplibre.cache.directory`.
  Q_PROPERTY(QString tileCacheDirectory READ tileCacheDirectory CONSTANT FINAL)
  /// The plugin's `maplibre.cache.size`: bytes, as decimal text
  /// (view::TileCacheMiB::bytes).
  Q_PROPERTY(QString tileCacheSize READ tileCacheSize CONSTANT FINAL)
  /// Where the station sprites are written (§5.5).
  Q_PROPERTY(QString spriteDirectory READ spriteDirectory CONSTANT FINAL)
  /// Every basemap's name, in map-type order: the map's basemap picker
  /// (§5.6) lists them after "Follow the theme".
  Q_PROPERTY(QStringList basemapNames READ basemapNames CONSTANT FINAL)
  /// The basemap the user picked (`map/basemap`): its row of basemapNames,
  /// or -1 while the basemap follows the theme (QML's currentIndex
  /// convention for "none").
  Q_PROPERTY(int chosenIndex READ chosenIndex NOTIFY choiceChanged FINAL)

 public:
  /// `cache_dir` holds the tile cache (maplibre/) and the sprites
  /// (sprites/); neither is created here. `settings` and `appearance` must
  /// outlive this object; on their thread.
  MapSettings(SettingsStore& settings, const Appearance& appearance,
              const std::filesystem::path& cache_dir,
              QObject* parent = nullptr);
  MapSettings(const MapSettings&) = delete;
  MapSettings& operator=(const MapSettings&) = delete;
  MapSettings(MapSettings&&) = delete;
  MapSettings& operator=(MapSettings&&) = delete;
  ~MapSettings() override;

  /// The basemap shown now.
  [[nodiscard]] view::Basemap shown() const noexcept { return shown_; }
  /// Stores the user's basemap (`map/basemap`), or none to follow the
  /// theme; basemapChanged() follows if the shown basemap changes.
  void choose(std::optional<view::Basemap> basemap);
  /// choose() for QML: row `index` of basemapNames, or the theme's for -1.
  /// Any other index is ignored.
  Q_INVOKABLE void chooseIndex(int index);

  [[nodiscard]] QStringList styleUrls() const;
  [[nodiscard]] int mapTypeIndex() const noexcept;
  [[nodiscard]] QString attribution() const;
  [[nodiscard]] QString tileCacheDirectory() const { return tile_cache_dir_; }
  [[nodiscard]] QString tileCacheSize() const { return tile_cache_size_; }
  [[nodiscard]] QString spriteDirectory() const { return sprite_dir_; }
  [[nodiscard]] static QStringList basemapNames();
  [[nodiscard]] int chosenIndex() const noexcept;

 Q_SIGNALS:
  void basemapChanged();
  /// The user's pick changed (chosenIndex).
  void choiceChanged();

 private:
  /// Resolves the basemap again from the store and the theme.
  void on_inputs_changed();

  SettingsStore* settings_;
  const Appearance* appearance_;
  view::Basemap shown_;
  std::optional<view::Basemap> chosen_;
  QString tile_cache_dir_;
  QString tile_cache_size_;
  QString sprite_dir_;
};

}  // namespace mov::app
