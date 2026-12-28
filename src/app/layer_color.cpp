// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/layer_color.hpp"

#include <QString>
#include <variant>

#include "mov/app/to_qstring.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/palette.hpp"

namespace mov::app {

int LayerColor::slot() const {
  const auto* const slot =
      color_ ? std::get_if<view::PaletteSlot>(&*color_) : nullptr;
  return slot != nullptr ? static_cast<int>(slot->index()) : -1;
}

QString LayerColor::own() const {
  const auto* const own =
      color_ ? std::get_if<view::OwnColor>(&*color_) : nullptr;
  return own != nullptr ? to_qstring(view::to_string(*own)) : QString{};
}

}  // namespace mov::app
