// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The hidden windows of Qt's offscreen surfaces stay when a close message
// comes to them (mov/ui/offscreen_surfaces.hpp).

#include <QGuiApplication>
#include <QString>
#include <QWindow>
#include <catch2/catch_test_macros.hpp>

#include "mov/ui/offscreen_surfaces.hpp"

TEST_CASE("A close message closes a window, and no offscreen surface",
          "[ui][offscreen_surfaces]") {
  const mov::ui::OffscreenSurfaceKeeper keeper{*qGuiApp};
  QWindow window;
  window.create();
  REQUIRE(window.handle() != nullptr);
  SECTION("a window") {
    CHECK(window.close());
    CHECK(window.handle() == nullptr);
  }
  SECTION("a surface's") {
    // As QOffscreenSurface names it, where the platform has no other surface.
    window.setObjectName(QStringLiteral("QOffscreenSurface"));
    CHECK_FALSE(window.close());
    CHECK(window.handle() != nullptr);
  }
}
