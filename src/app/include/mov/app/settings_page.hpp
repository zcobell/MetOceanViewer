// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QStringList>
#include <QtCore/QtTypes>

#include "mov/app/map_settings.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/tile_cache_clearer.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

/// The Settings dialog's values that no other view-model owns
/// (docs/gui-design.md §4.10): the basemap, the tile cache's size and its
/// Clear (the units and the display zone are DisplaySetting's). Each is a
/// menu: its rows' names and the chosen row, chosen with choose*(row). Every
/// change goes to the settings, which save it.
///
/// - The basemap is MapSettings::chooseIndex (row 0 follows the theme; then
///   MapSettings::basemapNames). Satellite's labels are MapSettings' own.
/// - The tile cache's size takes effect at the next start (decisions 86,
///   98): the map reads it when it is made. Clear empties the running
///   map's cache at once (decision 103) through a TileCacheClearer, and
///   tileCacheClear tells how that went.
///
/// GUI thread. Registered for QML by ui as the uncreatable type
/// `SettingsPage`. Not final: QML's registration derives from it.
class SettingsPage : public QObject {
  Q_OBJECT
  Q_PROPERTY(QStringList basemapNames READ basemapNames CONSTANT FINAL)
  Q_PROPERTY(int basemapIndex READ basemapIndex NOTIFY changed FINAL)
  /// "1 GiB", ... (view::tile_cache_menu).
  Q_PROPERTY(
      QStringList tileCacheNames READ tileCacheNames NOTIFY changed FINAL)
  Q_PROPERTY(int tileCacheIndex READ tileCacheIndex NOTIFY changed FINAL)
  /// How far a gauge can be from a run's station, in whole meters.
  Q_PROPERTY(int pairingTolerance READ pairingTolerance WRITE
                 setPairingTolerance NOTIFY changed FINAL)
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
               TileCacheClearer& clearer, QObject* parent = nullptr);
  SettingsPage(const SettingsPage&) = delete;
  SettingsPage& operator=(const SettingsPage&) = delete;
  SettingsPage(SettingsPage&&) = delete;
  SettingsPage& operator=(SettingsPage&&) = delete;
  ~SettingsPage() override;

  [[nodiscard]] static QStringList basemapNames();
  [[nodiscard]] int basemapIndex() const;
  [[nodiscard]] QStringList tileCacheNames() const;
  [[nodiscard]] int tileCacheIndex() const;
  [[nodiscard]] int pairingTolerance() const;
  /// One that is none of PairingTolerance's is logged and changes nothing.
  void setPairingTolerance(int meters);
  [[nodiscard]] TileCacheClear tileCacheClear() const noexcept {
    return clear_;
  }

  /// A row out of range is logged and changes nothing.
  Q_INVOKABLE void chooseBasemap(int row);
  Q_INVOKABLE void chooseTileCache(int row);
  /// Empties the map's tile cache now; tileCacheClear follows it. A
  /// failure is logged with its reason.
  Q_INVOKABLE void clearTileCache();

 Q_SIGNALS:
  void changed();
  void tileCacheClearChanged();

 private:
  [[nodiscard]] const view::Preferences& preferences() const;
  void set_clear(TileCacheClear state);

  SettingsStore* settings_;
  MapSettings* map_;
  TileCacheClearer* clearer_;
  TileCacheClear clear_ = TileCacheClear::Idle;
};

}  // namespace mov::app
