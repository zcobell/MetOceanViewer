// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include "mov/view/frosting.hpp"

class QQuickWindow;

namespace mov::ui {

/// What `window`'s scene graph renders with, for the view's rules
/// (view::renders_on_gpu). Only once the scene graph is initialized: before,
/// it says SoftwareAdaptation.
[[nodiscard]] view::RendererFacts renderer_facts(const QQuickWindow& window);

/// Sets `window`'s QML property `rendersOnGpu` (Main.qml), on the GUI thread,
/// as soon as its renderer is known. Until then it is false: nothing moves
/// (docs/gui-design.md §6.7).
void tell_renderer(QQuickWindow& window);

}  // namespace mov::ui
