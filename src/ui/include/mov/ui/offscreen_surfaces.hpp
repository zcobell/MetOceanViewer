// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>

class QEvent;
class QGuiApplication;

namespace mov::ui {

/// Keeps Qt's offscreen surfaces open until the application has ended.
///
/// On Windows such a surface is a hidden window. The scene graph and MapLibre
/// need it to give their graphics resources back after the visible window is
/// gone, and Qt does not close it itself. But a program that asks the
/// application to end by a close message to each of its windows (taskkill)
/// reaches it too, and then MapLibre's end is a crash.
///
/// GUI thread.
class OffscreenSurfaceKeeper : public QObject {
 public:
  /// Listens to `application`'s events from here on.
  explicit OffscreenSurfaceKeeper(QGuiApplication& application);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
};

}  // namespace mov::ui
