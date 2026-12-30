// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QtCore/QtTypes>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>

#include "mov/app/mapbox_setting.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/toast.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

/// The map's tile cache in the map's cache directory `cache_dir`: the
/// plugin's `maplibre.cache.directory`.
[[nodiscard]] std::filesystem::path tile_cache_dir(
    const std::filesystem::path& cache_dir);

class Appearance;
class NotificationListModel;
class SettingsStore;

/// What MapSettings reads and tells. Every reference must outlive it; on
/// its thread.
struct MapSettingsServices {
  SettingsStore& settings;
  const Appearance& appearance;
  MapboxSetting& mapbox;
  /// The fallback toast goes here.
  NotificationListModel& toasts;
  /// Bounds the start's wait for the token (map_token_wait).
  TimerSource& timers;
};

/// What the map is made with and shows over (docs/gui-design.md §5.1,
/// §5.5): the basemap, its service's plugin parameters, the tile cache's
/// place and size, and where the station sprites are kept.
///
/// - The basemap is view::resolve_basemap of the user's `map/basemap`,
///   Appearance::dark and whether the Mapbox token is usable
///   (MapboxSetting::usable): it follows the theme unless the user picked
///   one (decision 61), and a Mapbox pick without a usable token shows the
///   theme's OpenFreeMap basemap (fallback). basemapChanged() is emitted
///   when the answer changes, from any input.
/// - Each service is one map plugin (view::basemap_service_table). Main.qml
///   gives the plugin its service's styles (styleUrls(service), one map
///   type each) and shows the map type `mapTypeIndex`. A change of
///   `service`, or of `mapboxToken` while it is Mapbox, makes the map
///   again: the plugin's parameters are fixed when the map is made.
/// - A Mapbox pick makes the token load (MapboxSetting::load); the map is
///   made with a stored token at once, while Mapbox is asked (decision
///   117). Once it is known that the token cannot be used (none, refused,
///   unreadable, Mapbox unreachable), a warning toast says why, with "Use
///   OpenFreeMap" and "Open Settings"; it is replaced when the reason changes,
///   posted again when the user picks a Mapbox basemap again, and taken back
///   when there is no reason. A pick of another Mapbox basemap changes only the
///   map type: the token is not asked about again.
/// - The tile cache's directory and size are read once, here: the plugin
///   takes them when the map is made, so a new size applies at the next
///   start (decision 86). Mapbox's map keeps no disk cache (diskCache).
///
/// GUI thread. Registered for QML by ui as the uncreatable type
/// `MapSettings`. Not final: QML's registration derives from it.
class MapSettings : public ToastSource {
  Q_OBJECT
  /// The shown basemap's service: which plugin the map is made with.
  Q_PROPERTY(Service service READ service NOTIFY basemapChanged FINAL)
  /// The shown basemap's ground is satellite imagery
  /// (view::BasemapInfo::imagery): what lies on it is drawn for that.
  Q_PROPERTY(bool imagery READ imagery NOTIFY basemapChanged FINAL)
  /// The map type of the shown basemap in the theme: an index into
  /// styleUrls(service) and the plugin's supportedMapTypes.
  Q_PROPERTY(int mapTypeIndex READ mapTypeIndex NOTIFY basemapChanged FINAL)
  /// The shown basemap's attribution, plain text, its parts separated by
  /// spaces.
  Q_PROPERTY(QString attribution READ attribution NOTIFY basemapChanged FINAL)
  /// The same parts, each a map of `text` (plain) and `url` (its page).
  Q_PROPERTY(QVariantList attributionLinks READ attributionLinks NOTIFY
                 basemapChanged FINAL)
  /// The logo the shown basemap's terms require: an image's path in the
  /// app's QML module ("images/..."), or "" for none.
  Q_PROPERTY(
      QString attributionLogo READ attributionLogo NOTIFY basemapChanged FINAL)
  /// What the logo shows, for the accessibility tree; "" for none.
  Q_PROPERTY(QString attributionLogoName READ attributionLogoName NOTIFY
                 basemapChanged FINAL)
  /// The basemap is known, so the map may be made. False only from the
  /// start, while the token of a Mapbox pick is being read, for at most
  /// map_token_wait: a start makes one map, not OpenFreeMap's first.
  Q_PROPERTY(bool basemapSettled READ basemapSettled NOTIFY
                 basemapSettledChanged FINAL)
  /// The user's basemap cannot be shown (a Mapbox pick without a usable
  /// token): the theme's is shown instead.
  Q_PROPERTY(bool fallback READ fallback NOTIFY fallbackChanged FINAL)
  /// The Mapbox plugin's `maplibre.api.key`: the usable token while Mapbox
  /// is shown, else "".
  Q_PROPERTY(
      QString mapboxToken READ mapboxToken NOTIFY mapboxTokenChanged FINAL)
  /// The shown service's tiles may be kept on disk
  /// (view::BasemapServiceInfo::disk_cache): the map is made with the
  /// cache directory and size below; otherwise with
  /// `maplibre.cache.memory`.
  Q_PROPERTY(bool diskCache READ diskCache NOTIFY basemapChanged FINAL)
  /// The plugin's `maplibre.cache.directory`.
  Q_PROPERTY(QString tileCacheDirectory READ tileCacheDirectory CONSTANT FINAL)
  /// The plugin's `maplibre.cache.size`: bytes, as decimal text
  /// (view::TileCacheMiB::bytes).
  Q_PROPERTY(QString tileCacheSize READ tileCacheSize CONSTANT FINAL)
  /// Where the station sprites are written (§5.5).
  Q_PROPERTY(QString spriteDirectory READ spriteDirectory CONSTANT FINAL)
  /// The names of the styles to choose among (view::map_styles): the map's
  /// menu of them (§5.6) lists them after "Follow the theme".
  Q_PROPERTY(QStringList basemapNames READ basemapNames CONSTANT FINAL)
  /// The rows of basemapNames at which a service's styles start
  /// (view::starts_service): the menu sets them apart there.
  Q_PROPERTY(QList<int> serviceRows READ serviceRows CONSTANT FINAL)
  /// The row of basemapNames that is Satellite's (view::satellite_row), whose
  /// labels satelliteLabels turns on and off.
  Q_PROPERTY(int satelliteRow READ satelliteRow CONSTANT FINAL)
  /// The style the user picked (`map/basemap`): its row of basemapNames, or -1
  /// while the map follows the theme (QML's currentIndex convention for
  /// "none").
  Q_PROPERTY(int chosenIndex READ chosenIndex NOTIFY choiceChanged FINAL)
  /// Whether Satellite has labels (decision 162), chosen now or not.
  Q_PROPERTY(bool satelliteLabels READ satelliteLabels WRITE setSatelliteLabels
                 NOTIFY satelliteLabelsChanged FINAL)

 public:
  /// view::BasemapService, for QML; in its order.
  enum class Service : quint8 { OpenFreeMap, Mapbox };
  Q_ENUM(Service)

  /// The fallback toast's action: choose the theme's basemap.
  static constexpr ActionId use_openfreemap_action{1};
  /// The fallback toast's action: settingsRequested().
  static constexpr ActionId open_settings_action{2};

  /// The longest the map waits at the start for a Mapbox pick's token to
  /// be read before it is made with OpenFreeMap (basemapSettled).
  static constexpr std::chrono::milliseconds map_token_wait{2'000};

  /// `cache_dir` holds the tile cache (maplibre/) and the sprites
  /// (sprites/); neither is created here.
  MapSettings(const MapSettingsServices& services,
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
  /// theme; basemapChanged() follows if the shown basemap changes. A pick
  /// that cannot be shown says why, each time.
  void choose(std::optional<view::Basemap> basemap);
  /// choose() for the pickers: row `index` of basemapNames, or the theme's for
  /// -1. Satellite comes with its labels as satelliteLabels says. Any other
  /// index is ignored.
  Q_INVOKABLE void chooseIndex(int index);
  /// Stores whether Satellite has labels; the map changes if it shows it.
  void setSatelliteLabels(bool on);
  /// choose(none): the basemap follows the theme.
  Q_INVOKABLE void followTheme();

  /// `service`'s styles (view::service_styles), one map type each. The
  /// Mapbox plugin appends Mapbox's own default styles to its
  /// supportedMapTypes after ours, so ours keep their indices
  /// (mapTypeIndex), but the plugin's list is longer than this one.
  Q_INVOKABLE static QStringList styleUrls(Service service);
  [[nodiscard]] Service service() const noexcept;
  [[nodiscard]] bool imagery() const noexcept;
  [[nodiscard]] int mapTypeIndex() const noexcept;
  [[nodiscard]] QString attribution() const;
  [[nodiscard]] QVariantList attributionLinks() const;
  [[nodiscard]] QString attributionLogo() const;
  [[nodiscard]] QString attributionLogoName() const;
  [[nodiscard]] bool basemapSettled() const noexcept { return settled_; }
  [[nodiscard]] bool fallback() const noexcept;
  [[nodiscard]] QString mapboxToken() const;
  [[nodiscard]] bool diskCache() const noexcept;
  [[nodiscard]] QString tileCacheDirectory() const { return tile_cache_dir_; }
  [[nodiscard]] QString tileCacheSize() const { return tile_cache_size_; }
  [[nodiscard]] QString spriteDirectory() const { return sprite_dir_; }
  [[nodiscard]] static QStringList basemapNames();
  [[nodiscard]] static QList<int> serviceRows();
  [[nodiscard]] static int satelliteRow() noexcept;
  [[nodiscard]] int chosenIndex() const noexcept;
  [[nodiscard]] bool satelliteLabels() const noexcept;

  void act(ActionId id, RequestGeneration generation) override;

 Q_SIGNALS:
  void basemapChanged();
  /// The user's pick changed: another style, or Satellite with labels for
  /// Satellite without.
  void choiceChanged();
  void satelliteLabelsChanged();
  void mapboxTokenChanged();
  void fallbackChanged();
  void basemapSettledChanged();
  /// The user wants to see the token's settings, Settings › Map: the shell
  /// opens them.
  void settingsRequested();

 private:
  /// Stores the user's choice; one that cannot be shown says why.
  void store(view::BasemapChoice choice);
  /// Resolves the basemap again from the store, the theme and the token.
  void on_inputs_changed();
  /// The user's pick is a basemap whose service needs a token.
  [[nodiscard]] bool needs_token() const noexcept;
  /// Reads the token, when the user's pick needs one not yet read. Asked at
  /// the start, and when the pick comes to need one.
  void load_token();
  /// The toast that says why the pick is not shown, of this generation_.
  [[nodiscard]] Toast fallback_toast();
  /// Posts or takes back the fallback toast; settles the start's wait.
  void follow_token();
  /// The start's wait is over (basemapSettled).
  void settle_basemap();

  SettingsStore* settings_;
  const Appearance* appearance_;
  MapboxSetting* mapbox_;
  NotificationListModel* toasts_;
  view::Basemap shown_;
  /// shown_'s map type in the theme (mapTypeIndex).
  int map_type_;
  view::BasemapChoice choice_;
  QString mapbox_token_;
  QString tile_cache_dir_;
  QString tile_cache_size_;
  QString sprite_dir_;
  /// The fallback toast's request: counted, so a toast taken back is not
  /// acted on.
  std::uint64_t generation_ = 0;
  /// The token's state the fallback toast is up for, or none.
  std::optional<MapboxSetting::State> warned_;
  bool settled_ = true;
  /// Bounds the start's wait.
  std::unique_ptr<Timer> settle_timer_;
};

}  // namespace mov::app
