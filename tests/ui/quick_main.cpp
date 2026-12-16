// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Catch2 main of the QML harness tests (label qt): one QGuiApplication, on
// Qt Quick's software renderer, so a window renders offscreen with no GL on
// every CI platform. These tests load no map.

#include <QGuiApplication>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <catch2/catch_session.hpp>

int main(int argc, char* argv[]) {
  QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
  const QGuiApplication app(argc, argv);
  return Catch::Session().run(argc, argv);
}
