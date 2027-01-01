// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/session_end.hpp"

#include <QGuiApplication>
#include <QMetaObject>
#include <QObject>
#include <QSessionManager>
#include <Qt>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>

#include "mac_quit_reasons.hpp"
#include "mov/app/quit_guard.hpp"

#if defined(__APPLE__)
#include <QtLogging>
#endif

namespace mov::ui {

QMetaObject::Connection tell_login_end(const QGuiApplication& application,
                                       app::QuitGuard& guard,
                                       std::function<bool()> session_ends) {
  // Direct, as Qt asks for: its caller gives the system the answer.
  return QObject::connect(
      &application, &QGuiApplication::commitDataRequest, &guard,
      [&guard,
       session_ends = std::move(session_ends)](QSessionManager& manager) {
        if (session_ends() and not guard.request_log_out()) {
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
