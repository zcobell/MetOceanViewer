// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The user goes to another application and comes back, as the platform tells
// Qt.

#include <qpa/qwindowsysteminterface.h>

#include <QQuickWindow>
#include <Qt>
#include <catch2/catch_test_macros.hpp>

namespace mov::test {

/// Another application is in front: `window` is no longer the active one.
inline void leave_application(const QQuickWindow& window) {
  QWindowSystemInterface::handleFocusWindowChanged<
      QWindowSystemInterface::SynchronousDelivery>(nullptr,
                                                   Qt::ActiveWindowFocusReason);
  REQUIRE_FALSE(window.isActive());
}

/// `window` is the active one again.
inline void return_to_application(QQuickWindow& window) {
  QWindowSystemInterface::handleFocusWindowChanged<
      QWindowSystemInterface::SynchronousDelivery>(&window,
                                                   Qt::ActiveWindowFocusReason);
  REQUIRE(window.isActive());
}

}  // namespace mov::test
