// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QColor>
#include <QList>
#include <optional>

#include "mov/app/hwm_legend.hpp"

/// How the discs of a scatter plot of high-water marks look, in the window
/// (MarkDiscs) and in an image (paint_plot).
namespace mov::ui {

/// The discs of all classes.
struct DiscStyle {
  /// By app::HwmClass::ramp.
  QList<QColor> fills;
  /// Of every disc.
  QColor edge;
  double edge_width = 1.0;
  /// Of the largest class' discs, the edge included; a class's is a share of it
  /// (app::HwmClass::share).
  double radius = 5.0;
};

/// The discs of one class.
struct DiscLook {
  /// Of the whole disc, its edge included.
  double radius;
  double edge_width;
  QColor fill;
  QColor edge;

  /// The edge is inside the disc.
  [[nodiscard]] double fill_radius() const noexcept {
    return radius - edge_width;
  }
};

/// nullopt for a class that `style` has no color for: draw none of it. So it is
/// for the dry marks, and for all before the tokens are bound.
[[nodiscard]] std::optional<DiscLook> look_of(const app::HwmClass& of,
                                              const DiscStyle& style);

}  // namespace mov::ui
