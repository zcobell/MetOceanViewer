// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/app_services.hpp"

#include <QCoreApplication>
#include <QFileInfo>
#include <QSettings>
#include <QtCore/QtGlobal>
#include <filesystem>
#include <memory>
#include <utility>

#include "mov/app/settings_file.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/qnam_transport.hpp"
#include "mov/providers/transport.hpp"

namespace mov::app {

namespace {

[[nodiscard]] std::unique_ptr<providers::Transport> make_qnam_transport() {
  return std::make_unique<providers::QnamTransport>();
}

[[nodiscard]] std::unique_ptr<providers::Transport> make_transport(
    const AppServicesOptions& options) {
  if (not options.transport) {
    qFatal("AppServices: AppServicesOptions::transport is not set");
  }
  return options.transport();
}

}  // namespace

AppServicesOptions AppServicesOptions::for_user() {
  const QSettings user{QSettings::IniFormat, QSettings::UserScope,
                       QCoreApplication::organizationName(),
                       QCoreApplication::applicationName()};
  return AppServicesOptions{
      .settings_file = QFileInfo{user.fileName()}.filesystemFilePath(),
      .cache_dir = providers::CatalogStore::default_cache_dir(),
      .transport = make_qnam_transport,
  };
}

AppServicesOptions AppServicesOptions::in_directory(
    const std::filesystem::path& dir) {
  return AppServicesOptions{.settings_file = dir / "settings.ini",
                            .cache_dir = dir / "stations",
                            .transport = make_qnam_transport};
}

AppServices::AppServices(AppServicesOptions options)
    : settings_read_{read_settings_file(options.settings_file)},
      settings_{settings_read_.parsed.settings},
      settings_writer_{settings_, timer_source_, options.settings_file},
      network_{providers::NetworkOptions{.clock_start = clock_.now()},
               make_transport(options)},
      catalogs_{network_, std::move(options.cache_dir)},
      coops_{network_},
      usgs_{network_},
      ndbc_{network_},
      update_check_{network_} {}

AppServices::~AppServices() = default;

}  // namespace mov::app
