// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <filesystem>
#include <optional>

#include "mov/app/add_data.hpp"
#include "mov/app/all_stations.hpp"
#include "mov/app/also_here.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/catalog_refresher.hpp"
#include "mov/app/catalog_startup.hpp"
#include "mov/app/chart_page.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/compare.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/comparison_card.hpp"
#include "mov/app/comparison_export.hpp"
#include "mov/app/details.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/export.hpp"
#include "mov/app/file_saver.hpp"
#include "mov/app/first_run.hpp"
#include "mov/app/hover.hpp"
#include "mov/app/hwm_card.hpp"
#include "mov/app/hwm_classes_form.hpp"
#include "mov/app/hwm_export.hpp"
#include "mov/app/hwm_plot_panel.hpp"
#include "mov/app/hwm_walk.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/map_marks.hpp"
#include "mov/app/map_pointer.hpp"
#include "mov/app/map_scale.hpp"
#include "mov/app/map_settings.hpp"
#include "mov/app/mapbox_setting.hpp"
#include "mov/app/mapbox_token_check.hpp"
#include "mov/app/model_comparison.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/quit_guard.hpp"
#include "mov/app/recent_sessions.hpp"
#include "mov/app/release_check.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/saved_stations.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/selection_fetch.hpp"
#include "mov/app/session_commands.hpp"
#include "mov/app/session_parts.hpp"
#include "mov/app/sessions.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/settings_page.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/settings_writer.hpp"
#include "mov/app/shift_form.hpp"
#include "mov/app/side_panel_state.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/station_search.hpp"
#include "mov/app/stations_here.hpp"
#include "mov/app/tile_cache_clearer.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/units_form.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/app/usgs_key_setting.hpp"
#include "mov/app/zone_source.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/update_check.hpp"
#include "mov/view/country.hpp"

class QThreadPool;

namespace mov::app {

/// What AppState may pass to the view-models it builds: references into
/// AppServices, which outlives AppState. A view-model takes only the ones
/// it uses. A service joins this list when the first view-model needs it.
struct AppStateServices {
  Clock& clock;
  TimerSource& timer_source;
  /// The charts' (Details, compare): a zero delay of theirs ends before the
  /// window's next frame.
  TimerSource& chart_timers;
  /// The platform's time zones, for the query and Settings.
  const ZoneSource& zones;
  /// What the startup read of the settings file found, told in a toast.
  const SettingsReport& settings_report;
  /// The user's settings, read and written through the store.
  SettingsStore& settings_store;
  /// Listened to only (const): its writeFailed() becomes a toast.
  const SettingsWriter& settings_writer;
  /// The station catalogs: loaded at startup, refreshed.
  providers::CatalogStore& catalogs;
  /// The map's tile cache and sprites (MapSettings).
  const std::filesystem::path& map_cache_dir;
  /// Settings › Map's Clear (decision 103): ui's, over MapLibre.
  TileCacheClearer& tile_cache_clearer;
  /// Given the USGS key whenever one is found (usgs_key_sink).
  providers::Network& network;
  /// The data providers the selection's fetch asks.
  FetchProviders providers;
  /// The startup's key step (usgs_key.hpp).
  UsgsKeyStep usgs_key_step;
  /// GitHub's latest release (ReleaseCheck).
  providers::UpdateCheck& update_check;
  /// The USGS key under Settings › Data sources (UsgsKeySetting), and the
  /// Mapbox token (MapboxSetting).
  const SecretStore& secrets;
  /// Whether Mapbox takes the token (MapboxSetting).
  MapboxTokenCheck& mapbox_check;
  /// Add data's detections and netCDF reads, and an export's netCDF write
  /// (§3.4).
  NetcdfQueue& netcdf;
  /// The page and the painter of an exported image: ui's, over QImage and
  /// QPdfWriter.
  ChartPageSource chart_page;
  /// The same of a scatter plot.
  PlotPageSource plot_page;
  /// Where images are painted (FileSaverServices::image_pool).
  QThreadPool& image_pool;
  /// The home country (system_country): first in the Data panel (decision
  /// 113), and the one whose networks a first run shows (decision 122).
  std::optional<view::CountryCode> home_country;
};

/// What the QML window sees (docs/gui-design.md §4.1): the root window takes
/// it as its required property `appState`. Composition only: it owns the
/// view-models and connects them to the services and to each other (the
/// settings toasts: settings_toasts.hpp); what a view-model decides is in
/// the view-model, and AppState holds no state beyond them.
/// Its owner, ui::CompositionRoot, destroys it after the QML engine and
/// before AppServices. Registered for QML by ui as the uncreatable type
/// `AppState` (src/ui/qml_types/app_types.hpp). Not final: QML's
/// registration derives from every registered object type, creatable or
/// not.
class AppState : public QObject {
  Q_OBJECT
  Q_PROPERTY(mov::app::Appearance* appearance READ appearance CONSTANT FINAL)
  Q_PROPERTY(mov::app::NotificationListModel* notifications READ notifications
                 CONSTANT FINAL)
  Q_PROPERTY(
      mov::app::StationLayers* stationLayers READ stationLayers CONSTANT FINAL)
  Q_PROPERTY(mov::app::MapCamera* mapCamera READ mapCamera CONSTANT FINAL)
  Q_PROPERTY(mov::app::MapSettings* mapSettings READ mapSettings CONSTANT FINAL)
  Q_PROPERTY(mov::app::MapboxSetting* mapbox READ mapbox CONSTANT FINAL)
  Q_PROPERTY(mov::app::Selection* selection READ selection CONSTANT FINAL)
  Q_PROPERTY(mov::app::MapPointer* mapPointer READ mapPointer CONSTANT FINAL)
  Q_PROPERTY(mov::app::MapMarks* mapMarks READ mapMarks CONSTANT FINAL)
  Q_PROPERTY(
      mov::app::StationsHere* stationsHere READ stationsHere CONSTANT FINAL)
  Q_PROPERTY(mov::app::AlsoHere* alsoHere READ alsoHere CONSTANT FINAL)
  Q_PROPERTY(mov::app::DisplaySetting* displaySetting READ displaySetting
                 CONSTANT FINAL)
  Q_PROPERTY(mov::app::Query* query READ query CONSTANT FINAL)
  Q_PROPERTY(
      mov::app::ComparePanel* comparePanel READ comparePanel CONSTANT FINAL)
  Q_PROPERTY(mov::app::MapScale* mapScale READ mapScale CONSTANT FINAL)
  Q_PROPERTY(mov::app::Details* details READ details CONSTANT FINAL)
  /// What Details says of runs and gauges.
  Q_PROPERTY(mov::app::ComparisonCard* comparisonCard READ comparisonCard
                 CONSTANT FINAL)
  /// `export` is a word of QML's language.
  Q_PROPERTY(mov::app::Export* exporter READ exporter CONSTANT FINAL)
  Q_PROPERTY(mov::app::FileSaver* fileSaver READ fileSaver CONSTANT FINAL)
  Q_PROPERTY(mov::app::QuitGuard* quitGuard READ quitGuard CONSTANT FINAL)
  Q_PROPERTY(mov::app::SessionCommands* sessionCommands READ sessionCommands
                 CONSTANT FINAL)
  Q_PROPERTY(mov::app::RecentSessions* recentSessions READ recentSessions
                 CONSTANT FINAL)
  Q_PROPERTY(mov::app::CatalogRefresher* catalogRefresher READ catalogRefresher
                 CONSTANT FINAL)
  Q_PROPERTY(mov::app::FirstRun* firstRun READ firstRun CONSTANT FINAL)
  Q_PROPERTY(mov::app::Favorites* favorites READ favorites CONSTANT FINAL)
  Q_PROPERTY(
      mov::app::StationSearch* stationSearch READ stationSearch CONSTANT FINAL)
  Q_PROPERTY(
      mov::app::ReleaseCheck* releaseCheck READ releaseCheck CONSTANT FINAL)
  Q_PROPERTY(
      mov::app::SettingsPage* settingsPage READ settingsPage CONSTANT FINAL)
  Q_PROPERTY(mov::app::UsgsKeySetting* usgsKey READ usgsKey CONSTANT FINAL)
  Q_PROPERTY(mov::app::SidePanelState* sidePanel READ sidePanel CONSTANT FINAL)
  Q_PROPERTY(mov::app::ProjectLayerListModel* projectLayers READ projectLayers
                 CONSTANT FINAL)
  /// What the dialogs of a project layer's menu edit.
  Q_PROPERTY(mov::app::ShiftForm* shiftForm READ shiftForm CONSTANT FINAL)
  Q_PROPERTY(mov::app::UnitsForm* unitsForm READ unitsForm CONSTANT FINAL)
  Q_PROPERTY(mov::app::HwmClassesForm* hwmClassesForm READ hwmClassesForm
                 CONSTANT FINAL)
  /// The selected high-water mark.
  Q_PROPERTY(mov::app::HwmCard* hwmCard READ hwmCard CONSTANT FINAL)
  /// From a legend's row to its marks.
  Q_PROPERTY(mov::app::HwmWalk* hwmWalk READ hwmWalk CONSTANT FINAL)
  /// The scatter plot of a layer of high-water marks.
  Q_PROPERTY(mov::app::HwmPlotPanel* hwmPlot READ hwmPlot CONSTANT FINAL)
  /// What can be saved of a layer of high-water marks.
  Q_PROPERTY(mov::app::HwmExport* hwmExport READ hwmExport CONSTANT FINAL)
  /// What can be saved of the comparison of runs with a gauge.
  Q_PROPERTY(mov::app::ComparisonExport* comparisonExport READ comparisonExport
                 CONSTANT FINAL)
  /// "Compare all stations" of a run.
  Q_PROPERTY(mov::app::AllStations* allStations READ allStations CONSTANT FINAL)
  Q_PROPERTY(mov::app::AddData* addData READ addData CONSTANT FINAL)

 public:
  explicit AppState(AppStateServices services);
  AppState(const AppState&) = delete;
  AppState& operator=(const AppState&) = delete;
  AppState(AppState&&) = delete;
  AppState& operator=(AppState&&) = delete;
  ~AppState() override;

  [[nodiscard]] Appearance* appearance() noexcept { return &appearance_; }
  [[nodiscard]] NotificationListModel* notifications() noexcept {
    return &notifications_;
  }
  [[nodiscard]] StationLayers* stationLayers() noexcept {
    return &station_layers_;
  }
  [[nodiscard]] MapCamera* mapCamera() noexcept { return &map_camera_; }
  [[nodiscard]] MapSettings* mapSettings() noexcept { return &map_settings_; }
  [[nodiscard]] MapboxSetting* mapbox() noexcept { return &mapbox_; }
  [[nodiscard]] Selection* selection() noexcept { return &selection_; }
  [[nodiscard]] MapPointer* mapPointer() noexcept { return &map_pointer_; }
  [[nodiscard]] MapMarks* mapMarks() noexcept { return &map_marks_; }
  [[nodiscard]] StationsHere* stationsHere() noexcept {
    return &stations_here_;
  }
  [[nodiscard]] AlsoHere* alsoHere() noexcept { return &also_here_; }
  [[nodiscard]] DisplaySetting* displaySetting() noexcept {
    return &display_setting_;
  }
  [[nodiscard]] Query* query() noexcept { return &query_; }
  [[nodiscard]] ComparePanel* comparePanel() noexcept {
    return &compare_.panel();
  }
  [[nodiscard]] MapScale* mapScale() noexcept { return &map_scale_; }
  [[nodiscard]] Details* details() noexcept { return &details_; }
  [[nodiscard]] ComparisonCard* comparisonCard() noexcept {
    return &comparison_card_;
  }
  [[nodiscard]] Export* exporter() noexcept { return &export_; }
  [[nodiscard]] FileSaver* fileSaver() noexcept { return &file_saver_; }
  [[nodiscard]] QuitGuard* quitGuard() noexcept { return &quit_guard_; }
  [[nodiscard]] SessionCommands* sessionCommands() noexcept {
    return &session_commands_;
  }
  [[nodiscard]] RecentSessions* recentSessions() noexcept {
    return &recent_sessions_;
  }
  [[nodiscard]] CatalogRefresher* catalogRefresher() noexcept {
    return &catalog_refresher_;
  }
  [[nodiscard]] FirstRun* firstRun() noexcept { return &first_run_; }
  [[nodiscard]] Favorites* favorites() noexcept { return &favorites_; }
  [[nodiscard]] StationSearch* stationSearch() noexcept {
    return &station_search_;
  }
  /// The update check; the composition starts it after the catalogs'
  /// startup is ready (§4.5 step 3).
  [[nodiscard]] ReleaseCheck* releaseCheck() noexcept {
    return &release_check_;
  }
  [[nodiscard]] SidePanelState* sidePanel() noexcept { return &side_panel_; }
  [[nodiscard]] SettingsPage* settingsPage() noexcept {
    return &settings_page_;
  }
  [[nodiscard]] UsgsKeySetting* usgsKey() noexcept { return &usgs_key_; }
  [[nodiscard]] ProjectLayerListModel* projectLayers() noexcept {
    return &project_layers_;
  }
  [[nodiscard]] ShiftForm* shiftForm() noexcept { return &shift_form_; }
  [[nodiscard]] UnitsForm* unitsForm() noexcept { return &units_form_; }
  [[nodiscard]] HwmClassesForm* hwmClassesForm() noexcept {
    return &hwm_classes_form_;
  }
  [[nodiscard]] HwmCard* hwmCard() noexcept { return &hwm_card_; }
  [[nodiscard]] HwmWalk* hwmWalk() noexcept { return &hwm_walk_; }
  [[nodiscard]] HwmPlotPanel* hwmPlot() noexcept { return &hwm_plot_; }
  [[nodiscard]] HwmExport* hwmExport() noexcept { return &hwm_export_; }
  [[nodiscard]] ComparisonExport* comparisonExport() noexcept {
    return &comparison_export_;
  }
  [[nodiscard]] AllStations* allStations() noexcept { return &all_stations_; }
  [[nodiscard]] AddData* addData() noexcept { return &add_data_; }
  /// The selected station's fetch (§4.3); Details shows it.
  [[nodiscard]] SelectionFetch& selection_fetch() noexcept {
    return selection_fetch_;
  }
  /// What a session is taken from and put into.
  [[nodiscard]] SessionParts session_parts() noexcept {
    return {.files = add_data_,
            .layers = project_layers_,
            .networks = station_layers_,
            .answers = saved_answers_,
            .camera = map_camera_,
            .selection = selection_,
            .pairs = run_pairs_,
            .query = query_,
            .comparison = model_comparison_,
            .details = details_,
            .compare = compare_};
  }
  /// The session: opened, saved, started anew.
  [[nodiscard]] Sessions& sessions() noexcept { return sessions_; }
  /// The open session's answers, for whoever restores one: fill it before the
  /// query and the comparison are told of what to show.
  [[nodiscard]] SavedAnswers& saved_answers() noexcept {
    return saved_answers_;
  }
  /// The compared stations; its panel shows them to QML.
  [[nodiscard]] Compare& compare() noexcept { return compare_; }
  /// The composition starts it when the window is first exposed (§4.5).
  [[nodiscard]] CatalogStartup& catalog_startup() noexcept {
    return catalog_startup_;
  }

 private:
  /// Where every station is found.
  [[nodiscard]] StationSources stations() noexcept {
    return {.catalogs = station_layers_,
            .projects = project_layers_,
            .answers = &saved_answers_};
  }

  [[nodiscard]] StationSearchServices search_services(
      const SettingsStore& settings) noexcept {
    return {.stations = stations(),
            .selection = selection_,
            .compared = compare_.set(),
            .camera = map_camera_,
            .display = display_setting_,
            .settings = settings,
            .favorites = favorites_};
  }

  /// What export_ needs, once details_ and compare_ are there.
  [[nodiscard]] ExportServices export_services(AppStateServices& services);

  [[nodiscard]] Query::Sources query_sources() noexcept {
    return {.layers = station_layers_,
            .pairs = run_pairs_,
            .saved = saved_answers_};
  }
  [[nodiscard]] ModelComparison::Sources comparison_sources() noexcept {
    return {.pairs = run_pairs_,
            .layers = project_layers_,
            .query = query_,
            .saved = saved_answers_};
  }
  [[nodiscard]] ComparisonCard::Sources card_sources() noexcept {
    return {.details = details_,
            .comparison = model_comparison_,
            .pairs = run_pairs_,
            .query = query_,
            .display = display_setting_,
            .stations = stations()};
  }

  [[nodiscard]] AllStations::Services all_stations_services(
      const AppStateServices& services) noexcept;
  [[nodiscard]] AddDataServices add_data_services(
      const AppStateServices& services) noexcept;
  [[nodiscard]] SessionsServices sessions_services(
      const AppStateServices& services) noexcept;
  /// The connections between the parts, once all stand.
  void connect_parts(const AppStateServices& services);

  // Declared before what refers to them: destroyed after. And run_pairs_ before
  // whoever reads its inputs() when a layer or a catalog changes: the slots of
  // one signal run in the order they were connected.
  Appearance appearance_;
  NotificationListModel notifications_;
  StationLayers station_layers_;
  ProjectLayerListModel project_layers_;
  SavedAnswers saved_answers_;
  MapCamera map_camera_;
  MapboxSetting mapbox_;
  MapSettings map_settings_;
  Selection selection_;
  DisplaySetting display_setting_;
  RunPairs run_pairs_;
  Query query_;
  MapScale map_scale_;
  SelectionFetch selection_fetch_;
  ModelComparison model_comparison_;
  Details details_;
  ComparisonCard comparison_card_;
  Compare compare_;
  StationsHere stations_here_;
  AlsoHere also_here_;
  MapPointer map_pointer_;
  Hover hover_;
  MapMarks map_marks_;
  /// Before all that propose to it.
  FileSaver file_saver_;
  Export export_;
  CatalogRefresher catalog_refresher_;
  CatalogStartup catalog_startup_;
  FirstRun first_run_;
  Favorites favorites_;
  Recents recents_;
  StationSearch station_search_;
  ReleaseCheck release_check_;
  SettingsPage settings_page_;
  SidePanelState side_panel_;
  UsgsKeySetting usgs_key_;
  ShiftForm shift_form_;
  UnitsForm units_form_;
  HwmClassesForm hwm_classes_form_;
  HwmCard hwm_card_;
  HwmWalk hwm_walk_;
  HwmPlotPanel hwm_plot_;
  HwmExport hwm_export_;
  ComparisonExport comparison_export_{
      {.card = comparison_card_, .saver = file_saver_}};
  AllStations all_stations_;
  AddData add_data_;
  Sessions sessions_;
  RecentSessions recent_sessions_;
  SessionCommands session_commands_;
  QuitGuard quit_guard_;
};

}  // namespace mov::app
