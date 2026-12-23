// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QStringList>
#include <QtCore/QtTypes>
#include <vector>

#include "mov/app/map_settings.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/tile_cache_clearer.hpp"
#include "mov/app/zone_source.hpp"
#include "mov/view/display.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

/// The Settings dialog's values that no other view-model owns
/// (docs/gui-design.md §4.10, §9 G12): the units and display zone (one
/// setting, applied at once; Query mirrors it, decision 120), the basemap,
/// the tile cache's size and its Clear. Each is a menu: its rows' names and
/// the chosen row, chosen with choose*(row). Every change goes to the
/// settings, which save it.
///
/// - The basemap is MapSettings::choose (row 0 follows the theme; then
///   view::basemap_table's rows).
/// - The tile cache's size takes effect at the next start (decisions 86,
///   98): the map reads it when it is made. Clear empties the running
///   map's cache at once (decision 103) through a TileCacheClearer, and
///   tileCacheClear tells how that went.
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
  /// Where the last Clear is (TileCacheClear).
  Q_PROPERTY(TileCacheClear tileCacheClear READ tileCacheClear NOTIFY
                 tileCacheClearChanged FINAL)

 public:
  /// The tile cache's Clear: none asked yet (`Idle`), running, or its
  /// outcome. A Clear while one runs is ignored.
  enum class TileCacheClear : quint8 { Idle, Clearing, Cleared, Failed };
  Q_ENUM(TileCacheClear)

  /// Each reference outlives this object.
  SettingsPage(SettingsStore& settings, MapSettings& map,
               const ZoneSource& zones, TileCacheClearer& clearer,
               QObject* parent = nullptr);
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
  [[nodiscard]] TileCacheClear tileCacheClear() const noexcept {
    return clear_;
  }

  /// A row out of range is logged and changes nothing.
  Q_INVOKABLE void chooseUnits(int row);
  Q_INVOKABLE void chooseZone(int row);
  Q_INVOKABLE void chooseBasemap(int row);
  Q_INVOKABLE void chooseTileCache(int row);
  /// Empties the map's tile cache now; tileCacheClear follows it. A
  /// failure is logged with its reason.
  Q_INVOKABLE void clearTileCache();

 Q_SIGNALS:
  void changed();
  void zonesChanged();
  void tileCacheClearChanged();

 private:
  [[nodiscard]] const view::Preferences& preferences() const;
  void install_zones(std::vector<view::DisplayZone> zones);
  void on_settings_changed();
  void set_clear(TileCacheClear state);

  SettingsStore* settings_;
  MapSettings* map_;
  const ZoneSource* zones_;
  TileCacheClearer* clearer_;
  TileCacheClear clear_ = TileCacheClear::Idle;
  /// The system zone first; the stored default always in it.
  std::vector<view::DisplayZone> zone_menu_;
};

}  // namespace mov::app
