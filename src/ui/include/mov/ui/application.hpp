// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QQmlApplicationEngine>
#include <QString>
#include <QThreadPool>
#include <QVariantMap>
#include <expected>
#include <memory>
#include <optional>

#include "mov/app/app_services.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/ui/chart/frame_timers.hpp"
#include "mov/ui/mapbox_probe.hpp"
#include "mov/ui/maplibre_tile_cache.hpp"

class QQuickWindow;

namespace mov::ui {

/// The application's objects (docs/gui-design.md §4.1): AppServices, then
/// AppState, then the QML engine, made in that order and destroyed in the
/// reverse, as members are. The engine goes first, and with it every QML
/// object that refers to AppState; then AppState; then AppServices, whose
/// services AppState was given.
class CompositionRoot {
 public:
  /// Reads the settings file `options` names (blocking: main() and the
  /// tests only). The application passes AppServicesOptions::for_user()
  /// and MapboxApi{}; the self-test and the tests a scratch directory's
  /// and, but for the tests of the token check, NoMapboxCheck. The
  /// state's Appearance follows the platform's color scheme from here on
  /// (follow_system_color_scheme), so a QGuiApplication must exist.
  CompositionRoot(app::AppServicesOptions options,
                  const MapboxCheckChoice& mapbox_check);
  CompositionRoot(const CompositionRoot&) = delete;
  CompositionRoot& operator=(const CompositionRoot&) = delete;
  CompositionRoot(CompositionRoot&&) = delete;
  CompositionRoot& operator=(CompositionRoot&&) = delete;
  ~CompositionRoot();

  /// Loads the main window (app_identity::qml_module, main_window_type)
  /// with its required property app_identity::main_window_state_property
  /// set to the AppState, and any other initial `properties` (the GUI tests
  /// and the render self-test set openFreeMapStyles and mapboxStyles). Once
  /// per root: a second call fails. Returns the window, or why it did not
  /// load (the QML errors themselves are logged).
  [[nodiscard]] std::expected<QQuickWindow*, QString> load_main_window(
      QVariantMap properties = {});

  /// Starts the station layers' startup (app::CatalogStartup) once
  /// `window` has shown its first frame, so no request is made before the
  /// window is shown (docs/gui-design.md §4.5). The application's main
  /// window only: the self-test and the tests do not fetch.
  void start_catalogs_when_shown(QQuickWindow& window);

  [[nodiscard]] QQmlApplicationEngine& engine() noexcept { return engine_; }
  [[nodiscard]] app::AppState& state() noexcept { return state_; }
  /// The netCDF queue the state was given: the GUI tests hold it, to see
  /// Add data's files under way.
  [[nodiscard]] app::NetcdfQueue& netcdf() noexcept {
    return services_.netcdf();
  }

 private:
  app::AppServices services_;
  /// The chart draws once a frame of the main window (load_main_window).
  FrameTimerSource chart_timers_;
  /// The startup's read of the USGS key (app::stored_usgs_key), held for
  /// the session, and its context. Declared before the state: the read
  /// outlives the startup that waits on it, and is cancelled after it.
  QObject usgs_key_context_;
  std::optional<app::UsgsKeyLoad> usgs_key_load_;
  /// Settings › Map's Clear, over MapLibre (decision 103).
  MapLibreTileCacheClearer tile_cache_clearer_;
  /// Whether Mapbox takes the user's token (MapboxSetting, §5.1).
  std::unique_ptr<app::MapboxTokenCheck> mapbox_check_;
  /// Where images are painted. It joins after the state, whose FileSaver tells
  /// its task to stop, and before the application takes its fonts away.
  QThreadPool image_pool_;
  app::AppState state_;
  QQmlApplicationEngine engine_;
  bool loaded_ = false;
};

/// The application, called by main(): the startup steps
/// (mov/ui/startup.hpp) and register_fonts() (mov/ui/fonts.hpp), then either
/// the --self-test the command line asks for (mov/ui/self_test.hpp) or the main
/// window, with the files the command line names given to Add data
/// (mov/ui/files_to_open.hpp), and the event loop. Returns the exit code.
[[nodiscard]] int run_application(int& argc, char** argv);

}  // namespace mov::ui
