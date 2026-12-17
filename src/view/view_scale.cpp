// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/view_scale.hpp"

#include <cmath>

namespace mov::view {

StyleZoom ViewScale::zoom() const noexcept {
  // A sum of logarithms, not the log of a product, which can overflow:
  // value_ is finite and positive, so each term, and the zoom, is finite
  // (between about -1033 and 1065).
  return *StyleZoom::make(
      -(std::log2(world_pixels_at_zoom_0) + std::log2(value_)));
}

}  // namespace mov::view
