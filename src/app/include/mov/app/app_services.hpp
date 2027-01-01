// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <tuple>

#include "mov/app/clock.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/secret_store.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/settings_writer.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/zone_source.hpp"
#include "mov/core/time.hpp"
#include "mov/core/type_list.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/transport.hpp"
#include "mov/providers/update_check.hpp"
#include "mov/view/country.hpp"

namespace mov::app {

/// Where the services keep their files, and what they talk HTTP through.
struct AppServicesOptions {
  /// The settings file (IniFormat): read once as AppServices is made
  /// (decision 87), written by the SettingsWriter.
  std::filesystem::path settings_file;
  /// The station catalogs' cache directory (CatalogStore).
  std::filesystem::path catalog_cache_dir;
  /// The map's cache directory: its tile cache (maplibre/) and its
  /// station sprites (sprites/), docs/gui-design.md §5.1, §5.5.
  std::filesystem::path map_cache_dir;
  /// Makes the Network's transport, once (QnamTransport for the user;
  /// tests put a FakeTransport here). Must be set.
  std::function<std::unique_ptr<providers::Transport>()> transport;
  /// The secrets' keychain and fallback directory (docs/gui-design.md
  /// §4.12).
  SecretStoreOptions secrets;
  /// The home country (system_country; decision 113): the user's, or none
  /// where the machine must not decide (in_directory, tests).
  std::optional<view::CountryCode> home_country = std::nullopt;
  /// What AppServices' clock and its Network's start at; nullopt for the
  /// computer's clock. The tests that show recorded data set the day it is of.
  std::optional<core::Time> clock_start = std::nullopt;

  /// The user's: settings.ini in QStandardPaths::AppConfigLocation,
  /// CatalogStore's default cache directory (stations/ in
  /// AppLocalDataLocation) and map/ in QStandardPaths::CacheLocation, all
  /// named after the application (call it once the QCoreApplication has
  /// its names), QnamTransport, and the platform's keychain
  /// (SecretStoreOptions::for_user). Reads no file. Fatal when Qt cannot
  /// name one of those locations: a relative path would put the files in
  /// the working directory.
  [[nodiscard]] static AppServicesOptions for_user();
  /// Every file in `dir` (settings.ini, stations/, map/, secrets/), no keychain
  /// (SecretStoreOptions::files_only), and QnamTransport: the render
  /// self-test's and the tests', which must not touch the user's.
  [[nodiscard]] static AppServicesOptions in_directory(
      const std::filesystem::path& dir);
};

/// The services the view-models share (docs/gui-design.md §4.1), owned by
/// ui::CompositionRoot, which alone sees this object. AppState receives the
/// references it hands on (AppStateServices), never AppServices. Made and
/// destroyed on the GUI thread.
///
/// Teardown (after the event loop has returned), in this order:
/// 0. AppState has gone before: its FileSaver raised the flag that stops a file
///    being written, on the pool or on the netCDF queue, at the writer's next
///    poll. The file it was to replace is as it was.
/// 1. The destructor's body starts both queues' shutdowns, so neither
///    waits behind the other: the netCDF queue cancels every task
///    (cancel_all; the running read stops at its next poll), and the
///    settings writer stops its debounce, drops its queued writes and
///    queues the final snapshot (SettingsWriter::shut_down).
/// 2. The members go in reverse order of declaration: the update check
///    and the data providers (handles on the Network; a fetch in flight is
///    the Network's), the catalog store, then the Network, which shuts its
///    jobs down (their exchanges aborted, their heads cancelled) before
///    its transport goes (providers-design §6.4).
/// 3. The netCDF queue joins: it waits for the running read to reach its
///    next stop poll. A read blocked inside netCDF-C (a hung network
///    mount) never polls, and the join is then unbounded.
/// 4. The settings writer's queue runs the final write, then joins; nothing
///    cancels that write (decision 87).
///
/// The SecretStore has nothing to stop: an operation in flight is the
/// keychain thread's, which ~QCoreApplication stops after this object is
/// gone, within its bounds (mov/app/detail/keychain_thread.hpp). Its future
/// then finishes, with the answer or cancelled, and nothing here waits for
/// it.
class AppServices {
 public:
  /// Reads the settings file (blocking: main() only, decision 87).
  explicit AppServices(AppServicesOptions options);
  AppServices(const AppServices&) = delete;
  AppServices& operator=(const AppServices&) = delete;
  AppServices(AppServices&&) = delete;
  AppServices& operator=(AppServices&&) = delete;
  ~AppServices();

  [[nodiscard]] Clock& clock() noexcept { return clock_; }
  [[nodiscard]] const ZoneSource& zones() const noexcept { return zones_; }
  [[nodiscard]] TimerSource& timer_source() noexcept { return timer_source_; }
  /// What the startup read of the settings file found wrong (AppState
  /// tells it once, settings_report_toast).
  [[nodiscard]] const SettingsReport& settings_report() const noexcept {
    return settings_report_;
  }
  [[nodiscard]] SettingsStore& settings_store() noexcept {
    return settings_store_;
  }
  [[nodiscard]] SettingsWriter& settings_writer() noexcept {
    return settings_writer_;
  }
  [[nodiscard]] NetcdfQueue& netcdf() noexcept { return netcdf_; }
  /// The map's cache directory (AppServicesOptions::map_cache_dir).
  [[nodiscard]] const std::filesystem::path& map_cache_dir() const noexcept {
    return map_cache_dir_;
  }
  /// AppServicesOptions::home_country.
  [[nodiscard]] std::optional<view::CountryCode> home_country() const noexcept {
    return home_country_;
  }
  /// The USGS key and the Mapbox token. CatalogStartup reads the key
  /// (load_usgs_key) for network().set_usgs_key (§4.5).
  [[nodiscard]] const SecretStore& secrets() const noexcept { return secrets_; }
  [[nodiscard]] providers::Network& network() noexcept { return network_; }
  [[nodiscard]] providers::CatalogStore& catalogs() noexcept {
    return catalogs_;
  }
  /// A reference to each data provider, for the selection's fetch.
  [[nodiscard]] providers::DataProviderRefs data_providers() noexcept {
    return std::apply(
        [](auto&... provider) {
          return providers::DataProviderRefs{provider...};
        },
        data_providers_);
  }
  [[nodiscard]] providers::UpdateCheck& update_check() noexcept {
    return update_check_;
  }

 private:
  /// The public constructor's, with the settings file read: `options` is
  /// the public constructor's own, which this one moves from.
  AppServices(AppServicesOptions& options, SettingsRead read);

  SteadyWallClock clock_;
  PlatformZones zones_;
  QtTimerSource timer_source_;
  SettingsReport settings_report_;
  SettingsStore settings_store_;
  SettingsWriter settings_writer_;
  NetcdfQueue netcdf_;
  std::filesystem::path map_cache_dir_;
  std::optional<view::CountryCode> home_country_;
  SecretStore secrets_;
  providers::Network network_;
  providers::CatalogStore catalogs_;
  /// One per providers::DataProviders entry, each on network_.
  core::apply_types<providers::DataProviders, std::tuple> data_providers_;
  providers::UpdateCheck update_check_;
};

}  // namespace mov::app
