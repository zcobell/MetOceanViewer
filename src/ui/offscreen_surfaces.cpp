// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/offscreen_surfaces.hpp"

#include <QEvent>
#include <QGuiApplication>
#include <QLatin1StringView>
#include <QObject>

namespace mov::ui {

OffscreenSurfaceKeeper::OffscreenSurfaceKeeper(QGuiApplication& application) {
  application.installEventFilter(this);
}

bool OffscreenSurfaceKeeper::eventFilter(QObject* watched, QEvent* event) {
  // The name QOffscreenSurface::create() gives the window it makes, which no
  // list of the application's windows has.
  constexpr QLatin1StringView surface_window{"QOffscreenSurface"};
  if (event->type() != QEvent::Close or
      watched->objectName() != surface_window) {
    return QObject::eventFilter(watched, event);
  }
  event->ignore();
  return true;
}

}  // namespace mov::ui
