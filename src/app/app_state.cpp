// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/app_state.hpp"

#include <QObject>
#include <utility>

#include "mov/app/catalog_startup.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/details.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/network_tree_list_model.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/sessions.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/settings_toasts.hpp"
#include "mov/app/settings_writer.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/core/version.hpp"
#include "mov/view/group_states.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/type_states.hpp"
#include "mov/view/type_visibility.hpp"

namespace mov::app {

namespace {

/// Tells what the startup's read of the settings file found, and every write
/// that fails.
void tell_settings_faults(const SettingsReport& report,
                          const SettingsWriter& writer,
                          NotificationListModel& notifications) {
  if (auto toast = settings_report_toast(report)) {
    notifications.post(*std::move(toast));
  }
  QObject::connect(&writer, &SettingsWriter::writeFailed, &notifications,
                   [&notifications](const SettingsWriteError& error) {
                     notifications.post(settings_write_toast(error));
                   });
}

/// Opens the groups of the Data panel that the user left open, and remembers
/// every change (decision 113).
void remember_open_groups(NetworkTreeListModel& tree, SettingsStore& settings) {
  tree.set_saved_groups(settings.current().remembered.network_groups);
  tree.set_groups_editor([&settings](view::GroupStates groups) {
    settings.update([&groups](view::UserSettings& s) {
      s.remembered.network_groups = std::move(groups);
    });
  });
  QObject::connect(
      &settings, &SettingsStore::changed, &tree, [&settings, &tree] {
        tree.set_saved_groups(settings.current().remembered.network_groups);
      });
}

/// Shows the station types the user left on, and remembers every change
/// (`state/networkTypes`, decision 122). A first run (no setting differs
/// from its default) keeps `layers`' own start, which knows the home
/// country; a user from before the types were remembered gets every type's
/// default. Either is saved at once, so the next start is neither. The types of
/// a session with a file are the session's, not the user's.
void remember_shown_types(StationLayers& layers, const Sessions& sessions,
                          SettingsStore& settings) {
  const view::UserSettings& user = settings.current();
  const bool first_run = user == view::UserSettings{};
  if (not first_run) {
    layers.set_shown(view::saved_types(user.remembered.network_types,
                                       view::default_shown_types));
  }
  const auto save = [&layers, &sessions, &settings] {
    if (sessions.has_file()) {
      return;
    }
    settings.update([&layers](view::UserSettings& s) {
      s.remembered.network_types = view::with_shown(
          std::move(s.remembered.network_types), layers.shown());
    });
  };
  save();
  // Of the sessions, which go before the layers do.
  QObject::connect(&layers, &StationLayers::shownChanged, &sessions, save);
}

/// The in-view counts follow the camera once it settles (§5.4).
void count_in_view(const MapCamera& camera, StationLayers& layers) {
  QObject::connect(&camera, &MapCamera::settled, &layers, [&camera, &layers] {
    if (const auto& view = camera.settled_view()) {
      layers.set_count_box(view->box);
    }
  });
}

/// The rows of the project layers tell heights in the display units.
void tell_units(const DisplaySetting& display, ProjectLayerListModel& layers) {
  const auto tell = [&display, &layers] { layers.set_units(display.units()); };
  tell();
  QObject::connect(&display, &DisplaySetting::unitsChanged, &layers, tell);
}

/// The Range field reads the time that a file's data span: their chart's.
void tell_time_charted(Details& details, Query& query) {
  QObject::connect(details.chart(), &Chart::contentChanged, &query,
                   [&chart = *details.chart(), &query] {
                     query.set_charted(chart.content().span());
                   });
}

/// The tolerance chosen in the settings is what the open session's follows.
void follow_tolerance(SettingsStore& settings, RunPairs& pairs) {
  const auto tell = [&settings, &pairs] {
    pairs.set_default_tolerance(
        settings.current().preferences.pairing_tolerance);
  };
  tell();
  QObject::connect(&settings, &SettingsStore::changed, &pairs, tell);
}

/// A removed project layer's stations can be neither selected nor compared.
void forget_removed_layers(ProjectLayerListModel& layers, Selection& selection,
                           CompareSet& compared) {
  QObject::connect(&layers, &ProjectLayerListModel::removed, &selection,
                   &Selection::forget_layer);
  QObject::connect(&layers, &ProjectLayerListModel::removed, &compared,
                   &CompareSet::forget_layer);
  QObject::connect(&layers, &ProjectLayerListModel::replaced, &selection,
                   &Selection::forget_layers);
  QObject::connect(&layers, &ProjectLayerListModel::replaced, &compared,
                   &CompareSet::forget_layers);
}

/// Comparing and a scatter plot end each other: they show in one card
/// (HwmPlotPanel has the whole rule).
void take_turns(ComparePanel& compare, HwmPlotPanel& plot) {
  QObject::connect(&compare, &ComparePanel::comparingChanged, &plot,
                   [&compare, &plot] {
                     if (compare.comparing()) {
                       plot.close();
                     }
                   });
  QObject::connect(&plot, &HwmPlotPanel::activeChanged, &compare,
                   [&compare, &plot] {
                     if (plot.active()) {
                       compare.setComparing(false);
                     }
                   });
}

[[nodiscard]] ReleaseCheckServices services_of_release_check(
    const AppStateServices& services, NotificationListModel& toasts) {
  return {.check = services.update_check,
          .settings = services.settings_store,
          .toasts = toasts,
          .clock = services.clock,
          .timers = services.timer_source,
          .running = core::running_version()};
}

[[nodiscard]] FileSaverServices services_of_file_saver(
    const AppStateServices& services, NotificationListModel& toasts) {
  return {.netcdf = services.netcdf,
          .image_pool = services.image_pool,
          .toasts = toasts,
          .clock = services.clock,
          .timers = services.timer_source};
}

}  // namespace

AppState::AppState(AppStateServices services)
    : appearance_{services.settings_store},
      notifications_{services.timer_source},
      station_layers_{services.home_country},
      map_camera_{services.timer_source, services.settings_store},
      mapbox_{services.secrets, services.mapbox_check, services.timer_source},
      map_settings_{{.settings = services.settings_store,
                     .appearance = appearance_,
                     .mapbox = mapbox_,
                     .toasts = notifications_,
                     .timers = services.timer_source},
                    services.map_cache_dir},
      display_setting_{services.settings_store, services.zones, services.clock},
      run_pairs_{project_layers_, station_layers_},
      query_{selection_,
             {.layers = station_layers_,
              .pairs = run_pairs_,
              .saved = saved_answers_},
             services.clock,
             display_setting_},
      map_scale_{display_setting_},
      selection_fetch_{
          {.selection = selection_, .query = query_, .saved = saved_answers_},
          services.providers,
          services.clock,
          services.timer_source},
      model_comparison_{comparison_sources(), services.providers,
                        services.clock, services.timer_source},
      details_{{.selection = selection_,
                .query = query_,
                .display = display_setting_,
                .comparison = model_comparison_},
               selection_fetch_,
               stations(),
               services.clock,
               services.timer_source,
               services.chart_timers},
      comparison_card_{card_sources(), services.clock, services.timer_source},
      compare_{{.selection = selection_,
                .query = query_,
                .display = display_setting_,
                .details = details_,
                .stations = stations(),
                .saved = saved_answers_,
                .toasts = notifications_,
                .providers = services.providers,
                .clock = services.clock,
                .timers = services.timer_source,
                .chart_timers = services.chart_timers}},
      stations_here_{map_camera_, stations(), selection_, compare_.set()},
      also_here_{stations(), selection_, compare_.set()},
      map_pointer_{{.camera = map_camera_,
                    .stations = stations(),
                    .compared = compare_.set(),
                    .selection = selection_,
                    .here = stations_here_}},
      hover_{map_pointer_},
      map_marks_{selection_, hover_, compare_.set(), stations(), map_camera_},
      file_saver_{services_of_file_saver(services, notifications_)},
      export_{export_services(services)},
      quit_guard_{file_saver_},
      catalog_refresher_{services.catalogs, station_layers_, notifications_,
                         services.timer_source},
      catalog_startup_{CatalogStartupServices{
                           .catalogs = services.catalogs,
                           .clock = services.clock,
                           .usgs_key_step = std::move(services.usgs_key_step),
                           .on_usgs_key = usgs_key_sink(services.network)},
                       station_layers_, catalog_refresher_},
      first_run_{services.settings_store},
      favorites_{services.settings_store, selection_, notifications_},
      recents_{services.settings_store, selection_},
      station_search_{search_services(services.settings_store)},
      release_check_{services_of_release_check(services, notifications_)},
      settings_page_{services.settings_store, map_settings_,
                     services.tile_cache_clearer},
      side_panel_{services.settings_store},
      usgs_key_{services.secrets, services.network, services.timer_source},
      shift_form_{project_layers_, display_setting_},
      units_form_{project_layers_},
      hwm_classes_form_{project_layers_, services.settings_store,
                        notifications_},
      hwm_card_{project_layers_, selection_},
      hwm_walk_{project_layers_, selection_},
      hwm_plot_{project_layers_, selection_, hover_, services.timer_source},
      hwm_export_{{.layers = project_layers_,
                   .plot = hwm_plot_,
                   .clock = services.clock,
                   .saver = file_saver_},
                  std::move(services.plot_page)},
      all_stations_{all_stations_services(services)},
      add_data_{add_data_services(services)},
      sessions_{sessions_services(services)} {
  connect_parts(services);
}

AppState::~AppState() = default;

AllStations::Services AppState::all_stations_services(
    const AppStateServices& services) noexcept {
  return {.pairs = run_pairs_,
          .query = query_,
          .display = display_setting_,
          .selection = selection_,
          .saved = saved_answers_,
          .saver = file_saver_,
          .stations = stations(),
          .providers = services.providers,
          .clock = services.clock,
          .timers = services.timer_source};
}

AddDataServices AppState::add_data_services(
    const AppStateServices& services) noexcept {
  return {.queue = services.netcdf,
          .projects = project_layers_,
          .toasts = notifications_,
          .timers = services.timer_source,
          .clock = services.clock,
          .display = display_setting_,
          .settings = services.settings_store};
}

SessionsServices AppState::sessions_services(
    const AppStateServices& services) noexcept {
  return {.parts = session_parts(),
          .toasts = notifications_,
          .settings = services.settings_store,
          .display = display_setting_,
          .clock = services.clock,
          .timers = services.timer_source};
}

ExportServices AppState::export_services(AppStateServices& services) {
  return {.station = station_source(details_, stations()),
          .compare = compare_.export_source(),
          .chart_page = std::move(services.chart_page),
          .clock = services.clock,
          .saver = file_saver_};
}

void AppState::connect_parts(const AppStateServices& services) {
  tell_settings_faults(services.settings_report, services.settings_writer,
                       notifications_);
  remember_open_groups(*station_layers_.network_tree(),
                       services.settings_store);
  remember_shown_types(station_layers_, sessions_, services.settings_store);
  forget_removed_layers(project_layers_, selection_, compare_.set());
  tell_units(display_setting_, project_layers_);
  tell_time_charted(details_, query_);
  follow_tolerance(services.settings_store, run_pairs_);
  count_in_view(map_camera_, station_layers_);
  take_turns(*comparePanel(), hwm_plot_);
  QObject::connect(&add_data_, &AddData::sessionFound, &sessions_,
                   &Sessions::open);
}

}  // namespace mov::app
