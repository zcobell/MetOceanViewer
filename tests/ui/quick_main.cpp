// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Catch2 main of the QML harness tests (label qt): one QGuiApplication, on
// Qt Quick's software renderer, so a window renders offscreen with no GL on
// every CI platform, and the application's fonts (Inter, the icon font).
// These tests load no map.

#include <QGuiApplication>
#include <QLocale>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <catch2/catch_session.hpp>

#include "mov/ui/fonts.hpp"

int main(int argc, char* argv[]) {
  // Text the tests compare (dates, numbers) follows the default locale; pin
  // it, or a run on a machine set to another region (macOS uses the user's
  // region settings) formats "Sept 30" or "0,30" and fails.
  QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
  QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
  const QGuiApplication app(argc, argv);
  // tests/ui/test_fonts.cpp checks the registration itself.
  static_cast<void>(mov::ui::register_fonts());
  return Catch::Session().run(argc, argv);
}
