// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QDir>
#include <QElapsedTimer>
#include <QImage>
#include <QQuickWindow>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <utility>

#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"

namespace mov::test {

/// Saves the window's frame in the screenshots folder as `name`, once it is
/// still (knobs, popups and colors animate): two grabs alike, the animations'
/// time past.
inline void save_frame(QuickHarness& harness, const char* name) {
  QImage frame;
  QElapsedTimer since;
  since.start();
  REQUIRE(drive_until(
      [&] {
        QImage next = harness.window().grabWindow();
        const bool still =
            not next.isNull() and next == frame and since.elapsed() > 500;
        frame = std::move(next);
        return still;
      },
      std::chrono::seconds{10}));
  const QDir dir(QStringLiteral(MOV_SCREENSHOT_DIR));
  REQUIRE(dir.mkpath(QStringLiteral(".")));
  const QString path = dir.filePath(QString::fromUtf8(name));
  REQUIRE(frame.save(path));
  WARN("Screenshot: " << path.toStdString());
}

}  // namespace mov::test
