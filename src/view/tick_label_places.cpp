// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/tick_label_places.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <tuple>
#include <vector>

#include "mov/core/finite.hpp"
#include "mov/core/to_vector.hpp"

namespace mov::view {

namespace {

// The centre nearest its tick at which the label is inside the plot; nullopt
// where there is none. The first comparison is false for a NaN too.
std::optional<double> inside(const TickLabelBox& label, double plot_width_px) {
  if (not(label.width_px <= plot_width_px) or
      not core::is_finite(label.center_px)) {
    return std::nullopt;
  }
  const double half = label.width_px / 2.0;
  return std::clamp(label.center_px, half, plot_width_px - half);
}

}  // namespace

std::vector<std::optional<double>> place_tick_labels(
    std::span<const TickLabelBox> labels, double plot_width_px, double gap_px) {
  const auto wanted =
      core::to_vector(labels | std::views::transform(
                                   [plot_width_px](const TickLabelBox& label) {
                                     return inside(label, plot_width_px);
                                   }));

  // Each takes its place in the order in which they stay.
  auto order = core::to_vector(std::views::iota(std::size_t{0}, labels.size()));
  std::ranges::sort(order, std::ranges::less{}, [&](std::size_t i) {
    const bool moved = wanted[i] != labels[i].center_px;
    return std::tuple{not labels[i].names_date, moved, i};
  });

  std::vector<std::optional<double>> placed(labels.size());
  for (const std::size_t i : order) {
    const std::optional<double> here = wanted[i];
    const bool taken =
        std::ranges::any_of(order, [&](std::size_t other) -> bool {
          return here and placed[other] and
                 std::abs(*here - *placed[other]) <
                     ((labels[i].width_px + labels[other].width_px) / 2.0) +
                         gap_px;
        });
    if (not taken) {
      placed[i] = here;
    }
  }
  return placed;
}

}  // namespace mov::view
