// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <optional>
#include <string>

#include "mov/view/layer_color.hpp"
#include "mov/view/line_style.hpp"

namespace mov::view {

/// How a layer looks, whatever its data: what a session says of one, and
/// nothing for a file that was just added.
struct LayerLooks {
  /// Empty: the file's name.
  std::string name{};
  /// None: the next free one.
  std::optional<LayerColor> color{};
  LineStyle line = LineStyle::solid;
  bool shown = true;
  friend bool operator==(const LayerLooks&, const LayerLooks&) = default;
};

}  // namespace mov::view
