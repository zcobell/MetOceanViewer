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

/// What the platform does once an application has answered that the login
/// session may end.
enum class AfterCommit : std::uint8_t {
  /// It closes the windows, or asks the application to quit.
  closes_windows,
  /// It ends the process without a word more (Windows). So while a session is
  /// being saved the answer is no, and the application quits once it is saved.
  /// Windows then says which application it waits for, and goes on with the log
  /// out when that one is gone.
  ends_process
};
[[nodiscard]] AfterCommit after_commit();

/// Tells `guard` when the login session ends (log out, shutdown), so that the
/// main window then closes without a question, which would hold that up
/// (app::QuitGuard::login_ending). Until `guard` is destroyed.
///
/// It may not end after all: another application can refuse, and on X11 a
/// session manager may only want what there is to be saved (a checkpoint),
/// which Qt does not tell apart. So with the next key, pointer or touch event,
/// or when a window of the application is activated, the guard asks again
/// (login_goes_on). What is left: a window that is closed from the taskbar
/// after such a refusal, and that had no event since, closes without the
/// question.
///
/// Qt says so (QGuiApplication::commitDataRequest) on Windows and on X11 with a
/// session manager, and on macOS (quit_ends_session). It says nothing on
/// Wayland, nor on X11 without a session manager: there an ending session
/// either ends the process, or closes the window as its close button does, and
/// then the question is asked.
QMetaObject::Connection tell_login_end(
    const QGuiApplication& application, app::QuitGuard& guard,
    std::function<bool()> session_ends = quit_ends_session,
    AfterCommit after = after_commit());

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
