// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <optional>

#include "mov/view/layer_color.hpp"

namespace mov::app {

/// A project layer's color (view::LayerColor) on its way to QML, where
/// Tokens.sourceStyle makes a color of it; none for a station of a network,
/// whose color is its source's. QML's name is `layerColor`, and so is that of
/// every role and property that holds one, whatever it colors.
class LayerColor {
  Q_GADGET
  /// Its place in Tokens.projectPalette (view::PaletteSlot); -1 for a color of
  /// the user's own, and for none.
  Q_PROPERTY(int slot READ slot FINAL)
  /// The user's own color, "#rrggbb"; empty otherwise.
  Q_PROPERTY(QString own READ own FINAL)

 public:
  /// None.
  constexpr LayerColor() noexcept = default;
  // Implicit: it is the same color.
  constexpr LayerColor(view::LayerColor color) noexcept : color_{color} {}

  [[nodiscard]] constexpr const std::optional<view::LayerColor>& color()
      const noexcept {
    return color_;
  }
  [[nodiscard]] int slot() const;
  [[nodiscard]] QString own() const;

  friend constexpr bool operator==(const LayerColor&,
                                   const LayerColor&) = default;

 private:
  std::optional<view::LayerColor> color_;
};

}  // namespace mov::app
