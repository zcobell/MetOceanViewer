// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Apart from decimate.cpp on purpose: a second call of MinMaxIndex::query
// there stopped GCC 14 from inlining the one in decimate's column loop, which
// made decimate 2 to 17 % slower (the hidden benchmark "[decimate]", inside
// one run; docs/chart-design.md section 2.3).

#include <optional>
#include <span>

#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/view/decimate.hpp"
#include "mov/view/min_max_index.hpp"
#include "mov/view/plot_series.hpp"

namespace mov::view {

std::optional<core::ValueRange> visible_range(const PlotSeries& series,
                                              core::TimeRange window) {
  const std::span<const double> values = series.values();
  return series.index()
      .query(core::index_window(series.times(), window))
      .transform([values](const Extrema& e) {
        return core::ValueRange{.min = values[e.min], .max = values[e.max]};
      });
}

}  // namespace mov::view
