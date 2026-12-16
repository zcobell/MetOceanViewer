// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <filesystem>

/// Startup steps shared by run_application (mov/ui/application.hpp) and the
/// Qt tests, in call order. None of them touches the network: the map fetches
/// its style and tiles asynchronously, and offline is a normal state.
namespace mov::ui {

/// Makes Qt Quick render with the graphics API MapLibre Native Qt was built
/// for (chosen per platform in cmake/vcpkg-ports/maplibre-native-qt/
/// portfile.cmake). Qt requires it before the first QQuickWindow; the
/// application and the Qt tests call it first in main(), before the
/// QGuiApplication, as Qt's documentation advises.
void select_graphics_api();

/// Sets the application identity (names, organization, desktop file name,
/// from app_identity; it also namespaces QSettings), the version
/// from project(VERSION) and the window icon. Must run after the
/// QGuiApplication exists.
void set_application_metadata();

/// The directory a package ships proj.db in: app_identity::proj_data_dir
/// relative to the executable (share/metoceanviewer/proj beside bin/, or
/// Resources/proj in a macOS bundle; the build tree has the same layout).
/// Must run after the QGuiApplication exists.
[[nodiscard]] std::filesystem::path packaged_projection_data_dir();

/// The process-wide steps once the QGuiApplication exists, shared by
/// run_application and the Qt tests' main(): set_application_metadata(),
/// then PROJ pointed at packaged_projection_data_dir() if it holds a
/// proj.db (io::use_projection_data_dir_if_present).
void prepare_process();

}  // namespace mov::ui
