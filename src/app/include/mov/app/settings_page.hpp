// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QStringList>
#include <vector>

#include "mov/app/map_settings.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/zone_source.hpp"
#include "mov/view/display.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

/// The Settings dialog's values that no other view-model owns
/// (docs/gui-design.md §4.10, §9 G12): the default units and display zone
/// (which seed each new session, decision 73), the basemap, the tile
/// cache's size and its Clear. Each is a menu: its rows' names and the
/// chosen row, chosen with choose*(row). Every change goes to the settings,
/// which save it.
///
/// - The basemap is MapSettings::choose (row 0 follows the theme; then
///   view::basemap_table's rows).
/// - The tile cache's size and Clear take effect at the next start
///   (decisions 86, 98): the map reads its size when it is made, and the
///   start clears a marked cache before the map opens it
///   (clear_marked_tile_cache).
///
/// GUI thread. Registered for QML by ui as the uncreatable type
/// `SettingsPage`. Not final: QML's registration derives from it.
class SettingsPage : public QObject {
  Q_OBJECT
  Q_PROPERTY(QStringList unitNames READ unitNames CONSTANT FINAL)
  Q_PROPERTY(int unitIndex READ unitIndex NOTIFY changed FINAL)
  /// The platform's zones, the system's first; the system's alone until
  /// the platform's list is built (off the GUI thread). Rebuilt only then,
  /// or when the stored zone is not in it: several hundred rows, never at
  /// every settings write.
  Q_PROPERTY(QStringList zoneNames READ zoneNames NOTIFY zonesChanged FINAL)
  /// The stored zone's row; notified at every settings write and with the
  /// menu.
  Q_PROPERTY(int zoneIndex READ zoneIndex NOTIFY changed FINAL)
  Q_PROPERTY(QStringList basemapNames READ basemapNames CONSTANT FINAL)
  Q_PROPERTY(int basemapIndex READ basemapIndex NOTIFY changed FINAL)
  /// "1 GiB", ... (view::tile_cache_menu).
  Q_PROPERTY(
      QStringList tileCacheNames READ tileCacheNames NOTIFY changed FINAL)
  Q_PROPERTY(int tileCacheIndex READ tileCacheIndex NOTIFY changed FINAL)
  /// Clear was chosen: the next start clears the tile cache.
  Q_PROPERTY(bool tileCacheClearPending READ tileCacheClearPending NOTIFY
                 changed FINAL)

 public:
  /// Each reference outlives this object.
  SettingsPage(SettingsStore& settings, MapSettings& map,
               const ZoneSource& zones, QObject* parent = nullptr);
  SettingsPage(const SettingsPage&) = delete;
  SettingsPage& operator=(const SettingsPage&) = delete;
  SettingsPage(SettingsPage&&) = delete;
  SettingsPage& operator=(SettingsPage&&) = delete;
  ~SettingsPage() override;

  [[nodiscard]] static QStringList unitNames();
  [[nodiscard]] int unitIndex() const;
  [[nodiscard]] QStringList zoneNames() const;
  [[nodiscard]] int zoneIndex() const;
  [[nodiscard]] static QStringList basemapNames();
  [[nodiscard]] int basemapIndex() const;
  [[nodiscard]] QStringList tileCacheNames() const;
  [[nodiscard]] int tileCacheIndex() const;
  [[nodiscard]] bool tileCacheClearPending() const;

  /// A row out of range is logged and changes nothing.
  Q_INVOKABLE void chooseUnits(int row);
  Q_INVOKABLE void chooseZone(int row);
  Q_INVOKABLE void chooseBasemap(int row);
  Q_INVOKABLE void chooseTileCache(int row);
  /// Marks the tile cache to be cleared at the next start.
  Q_INVOKABLE void clearTileCache();

 Q_SIGNALS:
  void changed();
  void zonesChanged();

 private:
  [[nodiscard]] const view::Preferences& preferences() const;
  void install_zones(std::vector<view::DisplayZone> zones);
  void on_settings_changed();

  SettingsStore* settings_;
  MapSettings* map_;
  const ZoneSource* zones_;
  /// The system zone first; the stored default always in it.
  std::vector<view::DisplayZone> zone_menu_;
};

}  // namespace mov::app
