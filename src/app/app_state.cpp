// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/app_state.hpp"

#include <QObject>
#include <utility>

#include "mov/app/catalog_startup.hpp"
#include "mov/app/compare_chart_feed.hpp"
#include "mov/app/compare_fetch.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/network_tree_list_model.hpp"
#include "mov/app/notification_list_model.hpp"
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

/// Opens the groups of the Data tab that the user left open, and remembers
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
/// default. Either is saved at once, so the next start is neither.
void remember_shown_types(StationLayers& layers, SettingsStore& settings) {
  const view::UserSettings& user = settings.current();
  const bool first_run = user == view::UserSettings{};
  if (not first_run) {
    layers.set_shown(view::saved_types(user.remembered.network_types,
                                       view::default_shown_types));
  }
  const auto save = [&layers, &settings] {
    settings.update([&layers](view::UserSettings& s) {
      s.remembered.network_types = view::with_shown(
          std::move(s.remembered.network_types), layers.shown());
    });
  };
  save();
  QObject::connect(&layers, &StationLayers::shownChanged, &layers, save);
}

/// The in-view counts follow the camera once it settles (§5.4).
void count_in_view(const MapCamera& camera, StationLayers& layers) {
  QObject::connect(&camera, &MapCamera::settled, &layers, [&camera, &layers] {
    if (const auto& view = camera.settled_view()) {
      layers.set_count_box(view->box);
    }
  });
}

/// A removed project layer's stations can be neither selected nor compared.
void forget_removed_layers(ProjectLayerListModel& layers, Selection& selection,
                           CompareSet& compared) {
  QObject::connect(&layers, &ProjectLayerListModel::removed, &selection,
                   &Selection::forget_layer);
  QObject::connect(&layers, &ProjectLayerListModel::removed, &compared,
                   &CompareSet::forget_layer);
}

/// What the export of the comparison can say changes with the members, beside
/// what their chart tells.
void follow_comparison(const CompareSet& set, const CompareFetch& fetch,
                       const CompareChartFeed& feed, Export& exporter) {
  const auto changed = [&exporter] { Q_EMIT exporter.comparisonChanged(); };
  QObject::connect(&set, &CompareSet::added, &exporter, changed);
  QObject::connect(&set, &CompareSet::removed, &exporter, changed);
  QObject::connect(&set, &CompareSet::shownChanged, &exporter, changed);
  QObject::connect(&fetch, &CompareFetch::stateChanged, &exporter, changed);
  QObject::connect(&feed, &CompareChartFeed::measureChanged, &exporter,
                   changed);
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
      query_{selection_, station_layers_, services.clock, display_setting_},
      compare_set_{query_, stations()},
      map_pointer_{map_camera_, stations(), compare_set_, selection_},
      map_marks_{selection_, map_pointer_, compare_set_, stations()},
      map_scale_{display_setting_},
      selection_fetch_{selection_, query_, services.providers, services.clock,
                       services.timer_source},
      details_{{.selection = selection_,
                .query = query_,
                .display = display_setting_},
               selection_fetch_,
               stations(),
               services.clock,
               services.timer_source,
               services.chart_timers},
      compare_fetch_{{.set = compare_set_,
                      .query = query_,
                      .display = display_setting_,
                      .details = details_,
                      .projects = project_layers_},
                     services.providers,
                     services.clock,
                     services.timer_source},
      compare_chart_{{.set = compare_set_,
                      .fetch = compare_fetch_,
                      .display = display_setting_,
                      .stations = stations()},
                     services.clock,
                     services.chart_timers},
      compare_panel_{{.set = compare_set_,
                      .fetch = compare_fetch_,
                      .feed = compare_chart_,
                      .selection = selection_,
                      .query = query_,
                      .display = display_setting_,
                      .stations = stations(),
                      .clock = services.clock}},
      compare_announcer_{{.set = compare_set_,
                          .fetch = compare_fetch_,
                          .panel = compare_panel_,
                          .stations = stations(),
                          .toasts = notifications_}},
      export_{{.station = station_source(*details_.chart(), stations()),
               .comparison = comparison_source({.set = compare_set_,
                                                .fetch = compare_fetch_,
                                                .feed = compare_chart_},
                                               stations()),
               .netcdf = services.netcdf,
               .image_page = std::move(services.image_page),
               .image_pool = services.image_pool,
               .toasts = notifications_,
               .clock = services.clock,
               .timers = services.timer_source}},
      quit_guard_{export_},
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
      station_search_{StationSearchServices{.layers = station_layers_,
                                            .projects = project_layers_,
                                            .selection = selection_,
                                            .compared = compare_set_,
                                            .camera = map_camera_,
                                            .display = display_setting_,
                                            .settings = services.settings_store,
                                            .favorites = favorites_}},
      release_check_{ReleaseCheckServices{.check = services.update_check,
                                          .settings = services.settings_store,
                                          .toasts = notifications_,
                                          .clock = services.clock,
                                          .timers = services.timer_source,
                                          .running = core::version_number()}},
      settings_page_{services.settings_store, map_settings_,
                     services.tile_cache_clearer},
      side_panel_{services.settings_store},
      usgs_key_{services.secrets, services.network, services.timer_source},
      add_data_{services.netcdf, project_layers_, notifications_,
                services.timer_source} {
  connect_parts(services);
}

AppState::~AppState() = default;

void AppState::connect_parts(const AppStateServices& services) {
  tell_settings_faults(services.settings_report, services.settings_writer,
                       notifications_);
  remember_open_groups(*station_layers_.network_tree(),
                       services.settings_store);
  remember_shown_types(station_layers_, services.settings_store);
  forget_removed_layers(project_layers_, selection_, compare_set_);
  count_in_view(map_camera_, station_layers_);
  follow_comparison(compare_set_, compare_fetch_, compare_chart_, export_);
}

}  // namespace mov::app
