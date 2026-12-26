// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/app_services.hpp"

#include <QFileInfo>
#include <QStandardPaths>
#include <QString>
#include <QtCore/QtGlobal>
#include <algorithm>
#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>

#include "mov/app/locale_country.hpp"
#include "mov/app/map_settings.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/core/type_list.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/qnam_transport.hpp"
#include "mov/providers/transport.hpp"

namespace mov::app {

namespace {

/// One of each data provider, each on `network`.
template <class... P>
[[nodiscard]] std::tuple<P...> providers_on(providers::Network& network,
                                            core::TypeList<P...> /*list*/) {
  return std::tuple<P...>{P{network}...};
}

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
  // Not QSettings(IniFormat, UserScope, ...).fileName(): that constructor
  // reads the files it would use.
  const QString config =
      QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
  AppServicesOptions options{
      .settings_file = QFileInfo{config}.filesystemFilePath() / "settings.ini",
      .catalog_cache_dir = providers::CatalogStore::default_cache_dir(),
      .map_cache_dir = QFileInfo{QStandardPaths::writableLocation(
                                     QStandardPaths::CacheLocation)}
                           .filesystemFilePath() /
                       "map",
      .transport = make_qnam_transport,
      .secrets = SecretStoreOptions::for_user(),
      .home_country = system_country(),
  };
  // An empty location (Qt could not name it) gives a relative path.
  const std::array paths{options.settings_file, options.catalog_cache_dir,
                         options.map_cache_dir};
  if (const auto relative =
          std::ranges::find_if_not(paths, &std::filesystem::path::is_absolute);
      relative != paths.end()) {
    qFatal("AppServices: the platform names no directory for %s",
           qUtf8Printable(QString::fromStdU16String(relative->u16string())));
  }
  return options;
}

AppServicesOptions AppServicesOptions::in_directory(
    const std::filesystem::path& dir) {
  return AppServicesOptions{
      .settings_file = dir / "settings.ini",
      .catalog_cache_dir = dir / "stations",
      .map_cache_dir = dir / "map",
      .transport = make_qnam_transport,
      .secrets = SecretStoreOptions::files_only(dir / "secrets")};
}

AppServices::AppServices(AppServicesOptions options)
    : AppServices{options, read_settings_file(options.settings_file)} {}

AppServices::AppServices(AppServicesOptions& options, SettingsRead read)
    : clock_{options.clock_start},
      settings_report_{std::move(read.report)},
      settings_store_{read.settings},
      settings_writer_{settings_store_, timer_source_, options.settings_file,
                       settings_report_.clean() ? std::optional{read.settings}
                                                : std::nullopt},
      map_cache_dir_{std::move(options.map_cache_dir)},
      home_country_{options.home_country},
      secrets_{std::move(options.secrets)},
      network_{providers::NetworkOptions{.clock_start = clock_.now()},
               make_transport(options)},
      catalogs_{network_, std::move(options.catalog_cache_dir)},
      data_providers_{providers_on(network_, providers::DataProviders{})},
      update_check_{network_} {}

AppServices::~AppServices() {
  // Step 1 of the teardown (app_services.hpp): both shutdowns start before
  // either queue joins.
  netcdf_.cancel_all();
  settings_writer_.shut_down();
}

}  // namespace mov::app
