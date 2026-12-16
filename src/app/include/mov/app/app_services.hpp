// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <filesystem>
#include <functional>
#include <memory>

#include "mov/app/clock.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/settings_file.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/settings_writer.hpp"
#include "mov/app/timer.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/transport.hpp"
#include "mov/providers/update_check.hpp"

namespace mov::app {

/// Where the services keep their files, and what they talk HTTP through.
struct AppServicesOptions {
  /// The settings file (IniFormat): read once as AppServices is made
  /// (decision 87), written by the SettingsWriter.
  std::filesystem::path settings_file;
  /// The station catalogs' cache directory (CatalogStore).
  std::filesystem::path cache_dir;
  /// Makes the Network's transport, once (QnamTransport for the user;
  /// tests put a FakeTransport here). Must be set.
  std::function<std::unique_ptr<providers::Transport>()> transport;

  /// The user's: QSettings' user-scope INI file and CatalogStore's
  /// default cache directory, both named after the application (call it
  /// once the QCoreApplication has its names), and QnamTransport.
  [[nodiscard]] static AppServicesOptions for_user();
  /// Every file in `dir` (settings.ini, stations/), and QnamTransport: the
  /// render self-test's and the tests', which must not touch the user's.
  [[nodiscard]] static AppServicesOptions in_directory(
      const std::filesystem::path& dir);
};

/// The services the view-models share (docs/gui-design.md §4.1), owned by
/// ui::CompositionRoot, which alone sees this object. AppState receives the
/// references it hands on (AppStateServices), never AppServices. Made and
/// destroyed on the GUI thread.
///
/// Members are destroyed in reverse order of declaration, so the
/// declaration order is the teardown order of docs/gui-design.md §3.4:
/// the providers and the catalog store, then the Network (its jobs
/// cancelled before its transport goes, providers-design §6.4), then the
/// netCDF queue (cancels what is queued and waits for the running read),
/// then the settings writer (its final snapshot, then the join).
class AppServices {
 public:
  /// Reads the settings file (blocking: main() only).
  explicit AppServices(AppServicesOptions options);
  AppServices(const AppServices&) = delete;
  AppServices& operator=(const AppServices&) = delete;
  AppServices(AppServices&&) = delete;
  AppServices& operator=(AppServices&&) = delete;
  ~AppServices();

  [[nodiscard]] Clock& clock() noexcept { return clock_; }
  [[nodiscard]] TimerSource& timer_source() noexcept { return timer_source_; }
  /// What reading the settings file at startup found (one toast reports
  /// its problems, AppState).
  [[nodiscard]] const SettingsRead& settings_read() const noexcept {
    return settings_read_;
  }
  [[nodiscard]] SettingsStore& settings() noexcept { return settings_; }
  [[nodiscard]] SettingsWriter& settings_writer() noexcept {
    return settings_writer_;
  }
  [[nodiscard]] NetcdfQueue& netcdf() noexcept { return netcdf_; }
  [[nodiscard]] providers::Network& network() noexcept { return network_; }
  [[nodiscard]] providers::CatalogStore& catalogs() noexcept {
    return catalogs_;
  }
  [[nodiscard]] providers::CoopsProvider& coops() noexcept { return coops_; }
  [[nodiscard]] providers::UsgsProvider& usgs() noexcept { return usgs_; }
  [[nodiscard]] providers::NdbcProvider& ndbc() noexcept { return ndbc_; }
  [[nodiscard]] providers::UpdateCheck& update_check() noexcept {
    return update_check_;
  }

 private:
  SteadyWallClock clock_;
  QtTimerSource timer_source_;
  SettingsRead settings_read_;
  SettingsStore settings_;
  SettingsWriter settings_writer_;
  NetcdfQueue netcdf_;
  providers::Network network_;
  providers::CatalogStore catalogs_;
  providers::CoopsProvider coops_;
  providers::UsgsProvider usgs_;
  providers::NdbcProvider ndbc_;
  providers::UpdateCheck update_check_;
};

}  // namespace mov::app
