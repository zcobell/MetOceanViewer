// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// libFuzzer target: autoscale and value_ticks over any four doubles (a
// visible range, an extent and a spacing; docs/chart-design.md section
// 5.6). autoscale must accept exactly the finite, ordered ranges and make
// a PlotRange that holds them and keeps its invariant; value_ticks must
// return a finite positive step, at most max(intervals + 1, 3) ticks,
// strictly increasing and inside the range, every multiple of the step in
// it, and capped decimals. Under the fuzz preset's UBSan this also covers
// every double-to-integer conversion.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <optional>

#include "mov/core/series_ops.hpp"
#include "mov/view/tick_space.hpp"
#include "mov/view/value_axis.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size);

namespace {

namespace view = mov::view;

constexpr std::size_t input_size = 4 * sizeof(double);

void require(bool condition) {
  if (not condition) {
    std::abort();
  }
}

double ulp_of(double x) {
  constexpr double largest = std::numeric_limits<double>::max();
  return x < largest ? std::nextafter(x, largest) - x
                     : x - std::nextafter(x, 0.0);
}

void check_range(const view::PlotRange& r) {
  const double size = std::max(std::abs(r.min()), std::abs(r.max()));
  require(std::isfinite(r.min()) and std::isfinite(r.max()));
  require(r.min() < r.max());
  require(r.max() - r.min() > 64.0 * ulp_of(size));
}

void check_ticks(const view::PlotRange& r, view::TickSpace space) {
  const view::ValueTicks ticks = view::value_ticks(r, space);
  require(std::isfinite(ticks.step()) and ticks.step() > 0.0);
  require(ticks.decimals() >= 0 and
          ticks.decimals() <= view::max_tick_decimals);
  require(view::value_decimals(ticks) >= 1 and
          view::value_decimals(ticks) <= view::max_value_decimals);
  const std::size_t intervals = view::tick_intervals(space);
  require(intervals <= view::max_tick_intervals);
  require(ticks.count() <= std::max<std::size_t>(intervals + 1, 3));
  std::optional<double> previous;
  for (const double v : ticks.values()) {
    require(r.contains(v));
    require(not previous or *previous < v);
    previous = v;
  }
  const double before = static_cast<double>(ticks.first() - 1) * ticks.step();
  const double after =
      static_cast<double>(ticks.first() +
                          static_cast<std::int64_t>(ticks.count())) *
      ticks.step();
  require(before < r.min() and after > r.max());
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  if (size < input_size) {
    return 0;
  }
  double a = 0.0;
  double b = 0.0;
  view::TickSpace space{.extent_px = 0.0, .min_spacing_px = 0.0};
  std::memcpy(&a, data, sizeof a);
  std::memcpy(&b, data + sizeof a, sizeof b);
  std::memcpy(&space.extent_px, data + (2 * sizeof a), sizeof(double));
  std::memcpy(&space.min_spacing_px, data + (3 * sizeof a), sizeof(double));

  const auto range = view::autoscale(mov::core::ValueRange{.min = a, .max = b});
  const bool acceptable = std::isfinite(a) and std::isfinite(b) and a <= b;
  require(range.has_value() == acceptable);
  check_ticks(view::PlotRange::initial(), space);
  if (not range) {
    return 0;
  }
  check_range(*range);
  require(range->contains(a) and range->contains(b));
  check_ticks(*range, space);
  return 0;
}
