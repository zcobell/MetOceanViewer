// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QtQmlIntegration/qqmlintegration.h>

#include <QEvent>
#include <QObject>
#include <QQuickItem>

namespace mov::ui {

/// Keeps a touchpad's pinch from what lies under it. Qt offers the pinch to
/// each item under the pointer, with its handlers, from the top down until an
/// item accepts it. No handler ends that, whatever it does with the pinch, and
/// none of Qt's items does but PinchArea, which would take fingers on a touch
/// screen as well.
class PinchStop : public QQuickItem {
  Q_OBJECT
  QML_ELEMENT

 public:
  using QQuickItem::QQuickItem;

 protected:
  bool event(QEvent* event) override {
    if (event->type() == QEvent::NativeGesture) {
      event->accept();
      return true;
    }
    return QQuickItem::event(event);
  }
};

}  // namespace mov::ui
