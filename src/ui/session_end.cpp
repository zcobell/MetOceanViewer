// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/session_end.hpp"

#include <QCoreApplication>
#include <QEvent>
#include <QGuiApplication>
#include <QMetaObject>
#include <QObject>
#include <QSessionManager>
#include <Qt>
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

#include "mac_quit_reasons.hpp"
#include "mov/app/quit_guard.hpp"

#if defined(__APPLE__)
#include <QtLogging>
#endif

namespace mov::ui {

namespace {

/// Tells the guard that the login goes on, with the first sign of the user.
class UserWatch final : public QObject {
 public:
  explicit UserWatch(app::QuitGuard& guard) : guard_{guard} {}

  /// From now on.
  void start() { QCoreApplication::instance()->installEventFilter(this); }

  [[nodiscard]] bool eventFilter(QObject* watched, QEvent* event) override {
    if (watched->isWindowType() and is_user(event->type())) {
      QCoreApplication::instance()->removeEventFilter(this);
      guard_.login_goes_on();
    }
    return QObject::eventFilter(watched, event);
  }

 private:
  [[nodiscard]] static bool is_user(QEvent::Type type) noexcept {
    constexpr std::array signs{QEvent::KeyPress,   QEvent::MouseButtonPress,
                               QEvent::MouseMove,  QEvent::Wheel,
                               QEvent::TouchBegin, QEvent::TabletPress,
                               QEvent::FocusIn};
    return std::ranges::contains(signs, type);
  }

  app::QuitGuard& guard_;
};

}  // namespace

AfterCommit after_commit() {
  return QGuiApplication::platformName() == u"windows"
             ? AfterCommit::ends_process
             : AfterCommit::closes_windows;
}

QMetaObject::Connection tell_login_end(const QGuiApplication& application,
                                       app::QuitGuard& guard,
                                       std::function<bool()> session_ends,
                                       AfterCommit after) {
  // Direct, as Qt asks for: the windows may be closed right after it.
  return QObject::connect(
      &application, &QGuiApplication::commitDataRequest, &guard,
      [&guard, session_ends = std::move(session_ends), after,
       user = std::make_shared<UserWatch>(guard)](QSessionManager& manager) {
        if (not session_ends()) {
          return;
        }
        guard.login_ending();
        user->start();
        if (after == AfterCommit::ends_process and not guard.requestQuit()) {
          manager.cancel();
        }
      },
      Qt::DirectConnection);
}

bool ends_session(std::optional<std::uint32_t> reason) noexcept {
  return reason and
         std::ranges::contains(mac_quit_reasons::session_ends, *reason);
}

#if defined(__APPLE__)
bool quit_ends_session() {
  const std::optional<std::uint32_t> reason = mac_quit_reason();
  const bool ends = ends_session(reason);
  static bool logged = false;
  if (reason and not ends and *reason != mac_quit_reasons::quit_all and
      not logged) {
    logged = true;
    qInfo("quit event with the unknown reason 0x%08x; taken as the user's",
          static_cast<unsigned>(*reason));
  }
  return ends;
}
#else
bool quit_ends_session() { return true; }
#endif

}  // namespace mov::ui
