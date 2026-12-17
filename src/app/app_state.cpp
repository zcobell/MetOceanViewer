// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/app_state.hpp"

#include <QObject>
#include <utility>

#include "mov/app/catalog_startup.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/settings_toasts.hpp"
#include "mov/app/settings_writer.hpp"

namespace mov::app {

AppState::AppState(AppStateServices services)
    : notifications_{services.timer_source},
      map_camera_{services.timer_source},
      catalog_refresher_{services.catalogs, station_layers_, notifications_,
                         services.timer_source},
      catalog_startup_{CatalogStartupServices{
                           .catalogs = services.catalogs,
                           .network = services.network,
                           .clock = services.clock,
                           .timer_source = services.timer_source,
                           .read_usgs_key = std::move(services.read_usgs_key)},
                       station_layers_, catalog_refresher_} {
  if (auto toast = settings_report_toast(services.settings_report)) {
    notifications_.post(*std::move(toast));
  }
  QObject::connect(&services.settings_writer, &SettingsWriter::writeFailed,
                   &notifications_, [this](const SettingsWriteError& error) {
                     notifications_.post(settings_write_toast(error));
                   });
  // The in-view counts follow the camera once it settles (§5.4).
  QObject::connect(&map_camera_, &MapCamera::settled, &station_layers_, [this] {
    if (const auto& view = map_camera_.settled_view()) {
      station_layers_.set_view(view->box);
    }
  });
}

AppState::~AppState() = default;

}  // namespace mov::app
