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

/// Asks `guard` when the user logs out or the computer shuts down
/// (app::QuitGuard::request_log_out), and answers the system: no while there is
/// a question, or a session is being saved. Until `guard` is destroyed.
///
/// Then the system calls the log out off, or waits:
/// - macOS calls it off and names the application. The user logs out again.
/// - Windows says which application it waits for, and goes on once that one is
///   gone. After Cancel the user calls the log out off there.
/// - An X11 session manager calls it off, if it grants the interaction that Qt
///   asks for; else it closes the windows later, and the question is asked
///   then. It may also only want what there is to be saved (a checkpoint),
///   which Qt does not tell apart: the question comes then too, and an export
///   alone is cancelled.
///
/// The system need not wait for the answer: Windows lets the user log out
/// anyway, and each may end the process after a time of its own. What is not
/// saved is then lost.
///
/// Qt says so (QGuiApplication::commitDataRequest) on Windows, on X11 with a
/// session manager, and on macOS (quit_ends_session). It says nothing on
/// Wayland, nor on X11 without a session manager: there an ending session
/// either ends the process, or closes the window as its close button does, and
/// then that one's question is asked.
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
