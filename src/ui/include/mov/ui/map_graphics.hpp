// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <optional>

class QQuickWindow;

namespace mov::ui {

/// Why MapLibre cannot draw on this machine, in words for the user; nothing if
/// it can. MapLibre built for OpenGL calls OpenGL 3.0's functions and writes
/// its shaders in GLSL ES 3.00; where the driver lacks either, it ends the
/// program, so the main window is told before it makes a map (Main.qml's
/// mapProblem). Needs a QGuiApplication; makes an OpenGL context of its own for
/// the time of the call. Built for Metal or Vulkan, MapLibre has no such gap to
/// look for.
[[nodiscard]] std::optional<QString> map_graphics_problem();

/// The graphics API, driver and version that `window` is drawn with, for a
/// report: "OpenGL: Mesa llvmpipe (LLVM 19.1.7, 256 bits) 4.5 ...".
[[nodiscard]] QString graphics_description(const QQuickWindow& window);

/// The address that MapLibre opens the style file at `path` (absolute, with
/// forward slashes) by. It takes what follows "file://" for the path as it is,
/// so QUrl::fromLocalFile's file:///C:/... would name the file "/C:/..." on
/// Windows, which is none.
[[nodiscard]] QString map_style_address(const QString& path);

}  // namespace mov::ui
