// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_drawing.hpp"

namespace mov::app {

NowAndWindow now_and_window(core::TimeRange, core::Time) noexcept { return {}; }
SurfaceGeometry sanitized(SurfaceGeometry g) { return g; }
Drawing make_drawing(const DrawingInputs& in) {
  return {.viewport = in.viewport,
          .now = {},
          .width_px = 0,
          .half_column = {},
          .panes = {},
          .omitted_panes = {},
          .series = {},
          .ticks = {},
          .step = {},
          .zone = {}};
}
Overview make_overview(const ChartContent&, const std::vector<bool>&, double,
                       double) {
  return {};
}

}  // namespace mov::app
