// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/session_end.hpp"

#include <QGuiApplication>
#include <QMetaObject>
#include <QObject>
#include <Qt>

#include "mov/app/export.hpp"

namespace mov::ui {

QMetaObject::Connection cancel_export_at_session_end(
    const QGuiApplication& application, app::Export& exporter) {
  // Direct, as Qt asks for: the windows may be closed right after it.
  return QObject::connect(
      &application, &QGuiApplication::commitDataRequest, &exporter,
      [&exporter] {
        if (quit_ends_session()) {
          exporter.cancel();
        }
      },
      Qt::DirectConnection);
}

// macOS's is in session_end_mac.mm.
#if not defined(__APPLE__)
bool quit_ends_session() { return true; }
#endif

}  // namespace mov::ui
