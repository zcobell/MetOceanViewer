// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/letter_column.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <vector>

#include "mov/core/to_vector.hpp"

namespace mov::view {

namespace {

/// Neighbours that move as one, all to the mean of what they want.
struct Block {
  double sum;
  std::size_t count;
  [[nodiscard]] double mean() const noexcept {
    return sum / static_cast<double>(count);
  }
};

/// The non-decreasing values nearest to `wanted` in the least squares
/// (isotonic regression, by pooling neighbours that are out of order).
[[nodiscard]] std::vector<double> nearest_in_order(
    std::span<const double> wanted) {
  std::vector<Block> blocks;
  for (const double w : wanted) {
    Block last{.sum = w, .count = 1};
    while (not blocks.empty() and blocks.back().mean() > last.mean()) {
      last = {.sum = blocks.back().sum + last.sum,
              .count = blocks.back().count + last.count};
      blocks.pop_back();
    }
    blocks.push_back(last);
  }
  std::vector<double> out;
  out.reserve(wanted.size());
  for (const Block& block : blocks) {
    out.insert(out.end(), block.count, block.mean());
  }
  return out;
}

}  // namespace

std::optional<std::vector<double>> spread_labels(std::span<const double> wanted,
                                                 double pane_px) {
  const std::size_t count = wanted.size();
  if (count == 0) {
    return std::vector<double>{};
  }
  if (not(static_cast<double>(count) * letter_disc_px <= pane_px)) {
    return std::nullopt;
  }
  // From the first centre there can be to the last.
  const double room = pane_px - letter_disc_px;
  const auto gaps = static_cast<double>(count - 1);
  const double apart =
      count == 1 ? 0.0 : std::min(letter_spacing_px, room / gaps);

  auto order = core::to_vector(std::views::iota(std::size_t{0}, count));
  std::ranges::stable_sort(order, std::ranges::less{},
                           [wanted](std::size_t i) { return wanted[i]; });
  // Less the room that the discs above take, "no two too close" is "in order"
  // and "inside the pane" is one range for all of them, to which the nearest
  // values in order are then clamped.
  const auto above = [apart](std::size_t rank) {
    return static_cast<double>(rank) * apart;
  };
  std::vector<double> closed_up;
  closed_up.reserve(count);
  for (std::size_t rank = 0; rank < count; ++rank) {
    closed_up.push_back(wanted[order[rank]] - above(rank));
  }
  const std::vector<double> placed = nearest_in_order(closed_up);
  const double slack = std::max(0.0, room - (gaps * apart));

  std::vector<double> centres(count);
  for (std::size_t rank = 0; rank < count; ++rank) {
    centres[order[rank]] =
        (letter_disc_px / 2.0) +
        std::clamp(placed[rank] - (letter_disc_px / 2.0), 0.0, slack) +
        above(rank);
  }
  return centres;
}

}  // namespace mov::view
