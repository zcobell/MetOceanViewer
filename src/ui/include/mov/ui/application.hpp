// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QQmlApplicationEngine>
#include <QVariantMap>

#include "mov/app/app_services.hpp"
#include "mov/app/app_state.hpp"

namespace mov::ui {

/// The application's objects (docs/gui-design.md §4.1): AppServices, then
/// AppState, then the QML engine, made in that order and destroyed in the
/// reverse, as members are. The engine goes first, and with it every QML
/// object that refers to a view-model; then AppState, the view-models; then
/// AppServices, which the view-models refer to.
class Composition {
 public:
  Composition();
  Composition(const Composition&) = delete;
  Composition& operator=(const Composition&) = delete;
  Composition(Composition&&) = delete;
  Composition& operator=(Composition&&) = delete;
  ~Composition();

  /// Loads the main window (app_identity::qml_module, main_window_type)
  /// with its required property `appState` and any other initial
  /// `properties` (the GUI tests and the render self-test set
  /// basemapStyle). Returns false if it failed to load; the QML errors are
  /// already logged.
  [[nodiscard]] bool load_main_window(QVariantMap properties = {});

  [[nodiscard]] QQmlApplicationEngine& engine() noexcept { return engine_; }
  [[nodiscard]] app::AppState& state() noexcept { return state_; }

 private:
  app::AppServices services_;
  app::AppState state_;
  QQmlApplicationEngine engine_;
};

/// The application, called by main(): the startup steps (mov/ui/startup.hpp),
/// the packaged PROJ database, the --self-test modes (mov/ui/self_test.hpp),
/// then the Composition and the main window, and the event loop. Returns
/// the exit code.
[[nodiscard]] int run_application(int& argc, char** argv);

}  // namespace mov::ui
