// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/plot_series.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"

namespace mov::view {

namespace {

using Duration = core::Time::duration;

/// later - earlier for earlier < later, saturated at Duration's maximum: the
/// difference of two int64 counts can pass it, which only a span of 292
/// million years does.
Duration step_between(core::Time earlier, core::Time later) noexcept {
  const std::uint64_t diff =
      static_cast<std::uint64_t>(later.time_since_epoch().count()) -
      static_cast<std::uint64_t>(earlier.time_since_epoch().count());
  constexpr auto max = static_cast<std::uint64_t>(Duration::max().count());
  return Duration{static_cast<Duration::rep>(std::min(diff, max))};
}

/// The steps between successive times of `times`.
class Steps {
 public:
  explicit Steps(std::span<const core::Time> times) noexcept
      : times_{times} {}

  /// The number of steps: one less than the times, none without times.
  [[nodiscard]] std::size_t size() const noexcept {
    return times_.empty() ? 0 : times_.size() - 1;
  }
  /// Step k, from times[k] to times[k + 1]. Precondition: k < size().
  [[nodiscard]] Duration operator[](std::size_t k) const noexcept {
    return step_between(times_[k], times_[k + 1]);
  }

  /// The median (the upper middle of an even count) of steps [first, last),
  /// at most gap_step_neighbours of them; nullopt when there are none.
  [[nodiscard]] std::optional<Duration> local_median(
      std::size_t first, std::size_t last) const noexcept {
    if (first >= last) {
      return std::nullopt;
    }
    std::array<Duration, gap_step_neighbours> buffer{};
    const std::size_t count = std::min(last - first, buffer.size());
    for (std::size_t i = 0; i < count; ++i) {
      buffer[i] = (*this)[first + i];
    }
    const auto end = buffer.begin() + static_cast<std::ptrdiff_t>(count);
    const auto middle = buffer.begin() + static_cast<std::ptrdiff_t>(count / 2);
    std::ranges::nth_element(buffer.begin(), middle, end);
    return *middle;
  }

  /// Whether step k breaks the line by the gap rule: longer than
  /// gap_step_factor times the larger of the medians on either side.
  [[nodiscard]] bool breaks(std::size_t k) const noexcept {
    const std::size_t before = k - std::min(k, gap_step_neighbours);
    const std::size_t after = std::min(size(), k + 1 + gap_step_neighbours);
    // nullopt orders below every duration, so the larger of the two is the
    // side that has a median when only one has.
    const std::optional<Duration> local =
        std::max(local_median(before, k), local_median(k + 1, after));
    if (not local) {
      return false;
    }
    // factor * local passes Duration's maximum only when local is above
    // max / factor, and then no step is longer.
    return *local <= Duration::max() / gap_step_factor and
           (*this)[k] > gap_step_factor * *local;
  }

  /// The median of every step; nullopt without one.
  [[nodiscard]] std::optional<Duration> median() const {
    if (size() == 0) {
      return std::nullopt;
    }
    std::vector<Duration> all = core::to_vector(
        std::views::iota(std::size_t{0}, size()) |
        std::views::transform([this](std::size_t k) { return (*this)[k]; }));
    const auto middle =
        all.begin() + static_cast<std::ptrdiff_t>(all.size() / 2);
    std::ranges::nth_element(all, middle);
    return *middle;
  }

 private:
  std::span<const core::Time> times_;
};

/// The max tree of Runs::tree_ over `gaps`: empty without a gap.
std::vector<Duration> max_tree(std::span<const Duration> gaps) {
  if (gaps.empty()) {
    return {};
  }
  const std::size_t leaves = std::bit_ceil(gaps.size());
  std::vector<Duration> tree(2 * leaves, Duration::zero());
  std::ranges::copy(gaps, tree.begin() + static_cast<std::ptrdiff_t>(leaves));
  for (std::size_t i = leaves; i-- > 1;) {
    tree[i] = std::max(tree[2 * i], tree[(2 * i) + 1]);
  }
  return tree;
}

}  // namespace

Runs::Runs(std::vector<std::size_t> ends, std::vector<Duration> gaps)
    : ends_{std::move(ends)},
      gaps_{std::move(gaps)},
      tree_{max_tree(gaps_)} {}

std::optional<std::size_t> Runs::run_of(std::size_t i) const noexcept {
  if (ends_.empty() or i >= ends_.back()) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(
      std::ranges::distance(ends_.begin(), std::ranges::upper_bound(ends_, i)));
}

std::optional<std::size_t> Runs::next_gap_at_least(
    std::size_t j, Duration at_least) const noexcept {
  if (j >= gaps_.size()) {
    return std::nullopt;
  }
  if (at_least <= Duration::zero()) {
    return j;  // every gap is at least 1 ms
  }
  const std::size_t leaves = tree_.size() / 2;
  // Up: from leaf j to the first subtree at or right of it whose maximum
  // reaches at_least. Node 1 is the root, and a right child is odd.
  std::size_t node = leaves + j;
  while (tree_[node] < at_least) {
    while (node % 2 == 1) {
      node /= 2;
      if (node == 0) {
        return std::nullopt;  // climbed out of the root's right edge
      }
    }
    ++node;
  }
  // Down: the leftmost leaf of that subtree that reaches at_least.
  while (node < leaves) {
    node *= 2;
    if (tree_[node] < at_least) {
      ++node;
    }
  }
  return node - leaves;  // a padding leaf holds zero and is never chosen
}

PlotSeries PlotSeries::make(const core::TimeSeries& s) {
  const std::span<const core::Time> times = s.times();
  const std::span<const core::Sample> samples = s.samples();
  const Steps steps{times};
  const auto value_count = static_cast<std::size_t>(
      std::ranges::count_if(samples, &core::Sample::is_value));

  PlotSeries out;
  out.times_.reserve(value_count);
  out.values_.reserve(value_count);
  std::vector<std::size_t> ends;
  std::vector<Duration> gaps;
  for (std::size_t i = 0; i < samples.size(); ++i) {
    const std::optional<double> value = samples[i].value();
    if (not value) {
      continue;
    }
    const bool continues =
        i > 0 and samples[i - 1].is_value() and not steps.breaks(i - 1);
    if (not continues and not out.times_.empty()) {
      ends.push_back(out.times_.size());
      gaps.push_back(step_between(out.times_.back(), times[i]));
    }
    out.times_.push_back(times[i]);
    out.values_.push_back(*value);
  }
  if (not out.times_.empty()) {
    ends.push_back(out.times_.size());
  }
  out.runs_ = Runs{std::move(ends), std::move(gaps)};
  out.step_ = value_count >= 2 ? steps.median() : std::nullopt;
  return out;
}

}  // namespace mov::view
