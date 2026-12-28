// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// A window whose device pixel ratio is not its screen's.

#include <private/qwindow_p.h>

#include <QCoreApplication>
#include <QEvent>
#include <QScreen>
#include <QWindow>
#include <catch2/catch_test_macros.hpp>

namespace mov::test {

/// Gives `window` the device pixel ratio `ratio` and leaves its screen's: as
/// under Wayland's fractional scaling, where the compositor tells each window
/// its ratio and the screen has a whole one.
inline void set_window_ratio(QWindow& window, double ratio) {
  const double screen = window.screen()->devicePixelRatio();
  QWindowPrivate::get(&window)->devicePixelRatio = ratio;
  QEvent changed{QEvent::DevicePixelRatioChange};
  QCoreApplication::sendEvent(&window, &changed);
  REQUIRE(window.devicePixelRatio() == ratio);
  REQUIRE(window.screen()->devicePixelRatio() == screen);
}

}  // namespace mov::test
