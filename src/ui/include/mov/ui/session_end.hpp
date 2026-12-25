// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QMetaObject>

#include "mov/app/export.hpp"

class QGuiApplication;

namespace mov::ui {

/// Cancels the export under way when the session ends (log out, shutdown), so
/// that the main window then closes without the question of app::QuitGuard,
/// which would hold the session up. Until `exporter` is destroyed.
///
/// Qt says so (QGuiApplication::commitDataRequest) on Windows and on X11 with a
/// session manager, and on macOS (quit_ends_session). It says nothing on
/// Wayland: there an ending session either ends the process, or closes the
/// window as its button does, which is asked about.
///
/// A session whose end another application then refuses goes on, with the
/// export cancelled.
QMetaObject::Connection cancel_export_at_session_end(
    const QGuiApplication& application, app::Export& exporter);

/// Within commitDataRequest: whether the session ends. On macOS Qt makes the
/// request at every quit, and the system's quit event says what it is for;
/// elsewhere it is only made for a session.
[[nodiscard]] bool quit_ends_session();

}  // namespace mov::ui
