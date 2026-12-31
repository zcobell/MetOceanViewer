// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QMetaObject>
#include <cstdint>
#include <functional>
#include <optional>

class QGuiApplication;

namespace mov::app {
class QuitGuard;
}  // namespace mov::app

namespace mov::ui {

/// Within commitDataRequest: whether the session ends. On macOS Qt makes the
/// request at every quit, and the system's quit event says what it is for
/// (ends_session); elsewhere it is only made for a session.
[[nodiscard]] bool quit_ends_session();

/// Tells `guard` when the login session ends (log out, shutdown), so that the
/// main window then closes without a question, which would hold that up
/// (app::QuitGuard::end_login). Until `guard` is destroyed.
///
/// Qt says so (QGuiApplication::commitDataRequest) on Windows and on X11 with a
/// session manager, and on macOS (quit_ends_session). It says nothing on
/// Wayland, nor on X11 without a session manager: there an ending session
/// either ends the process, or closes the window as its close button does, and
/// then the question is asked.
QMetaObject::Connection tell_login_end(
    const QGuiApplication& application, app::QuitGuard& guard,
    std::function<bool()> session_ends = quit_ends_session);

/// Whether a macOS quit event with this reason (its kAEQuitReason, a code of
/// four characters; nullopt for an event without one, or for no event) is for
/// the end of the session: a log out, a restart or a shutdown.
///
/// No for a reason that is not known. The user is then asked about what is not
/// saved: a needless question costs a click, and at worst holds a log out up,
/// while a needless silence costs the work.
[[nodiscard]] bool ends_session(std::optional<std::uint32_t> reason) noexcept;

/// macOS only (session_end_mac.mm): the reason of the quit event being handled,
/// for ends_session.
[[nodiscard]] std::optional<std::uint32_t> mac_quit_reason();

}  // namespace mov::ui
