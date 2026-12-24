// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/plot_series.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/view/min_max_index.hpp"
#include "mov/view/time_steps.hpp"

namespace mov::view {

namespace {

using Duration = core::Time::duration;

/// max's identity over gaps, which are at least 1 ms: the tree's padding.
constexpr Duration max_identity = Duration::zero();

/// step <= gap_step_factor * local, without overflow: a local step above
/// max / factor is beaten by no step.
bool within_factor(Duration step, Duration local) noexcept {
  return local > Duration::max() / gap_step_factor or
         step <= gap_step_factor * local;
}

/// The median of a window of at most gap_step_neighbours steps, the lower
/// middle of an even count; nullopt for an empty window.
std::optional<Duration> lower_median(
    std::span<const Duration> window) noexcept {
  assert(window.size() <= gap_step_neighbours);
  if (window.empty()) {
    return std::nullopt;
  }
  std::array<Duration, gap_step_neighbours> buffer{};
  const auto end = std::ranges::copy(window, buffer.begin()).out;
  const auto middle =
      buffer.begin() + static_cast<std::ptrdiff_t>((window.size() - 1) / 2);
  std::ranges::nth_element(buffer.begin(), middle, end);
  return *middle;
}

/// Whether steps[k] breaks the line by the gap rule (K2): longer than
/// gap_step_factor times the larger of the lower medians of the up to
/// gap_step_neighbours steps on either side.
bool breaks_by_step(std::span<const Duration> steps, std::size_t k) noexcept {
  const std::size_t before_count = std::min(k, gap_step_neighbours);
  const std::span<const Duration> before =
      steps.subspan(k - before_count, before_count);
  const std::span<const Duration> after =
      steps.subspan(k + 1, std::min(steps.size() - k - 1, gap_step_neighbours));
  const Duration step = steps[k];
  // A side's median is at least its smallest step, so a step within the
  // factor of either side's smallest is within the factor of the local
  // step. Exact, and it leaves the medians to the steps near outages and
  // cadence changes.
  const auto within_smallest = [step](std::span<const Duration> side) {
    return not side.empty() and within_factor(step, std::ranges::min(side));
  };
  if (within_smallest(before) or within_smallest(after)) {
    return false;
  }
  const std::optional<Duration> before_median = lower_median(before);
  const std::optional<Duration> after_median = lower_median(after);
  if (not before_median and not after_median) {
    return false;  // no neighbouring step to judge it by
  }
  const Duration local = std::max({before_median.value_or(Duration::zero()),
                                   after_median.value_or(Duration::zero())});
  return not within_factor(step, local);
}

/// Whether the line runs through step k, from sample k to sample k + 1
/// (K2): both are values, and the step does not break by the gap rule.
bool joined(std::span<const core::Sample> samples,
            std::span<const Duration> steps, std::size_t k) noexcept {
  return samples[k].is_value() and samples[k + 1].is_value() and
         not breaks_by_step(steps, k);
}

/// A PlotSeries' parts before its runs are built.
struct Packed {
  std::vector<core::Time> times;
  std::vector<double> values;
  std::vector<std::size_t> ends;
  std::vector<Duration> gaps;
};

/// The runs are chunk_by(joined) over the series' indices, keeping the
/// chunks of values (a non-value is a chunk of one). This is that
/// partition fused, in one pass, with the compaction of the values into the
/// packed arrays and with the gaps between successive runs.
Packed pack_runs(const core::TimeSeries& s, std::span<const Duration> steps) {
  const std::span<const core::Time> times = s.times();
  const std::span<const core::Sample> samples = s.samples();
  const auto value_count = static_cast<std::size_t>(
      std::ranges::count_if(samples, &core::Sample::is_value));
  Packed p;
  p.times.reserve(value_count);
  p.values.reserve(value_count);
  for (std::size_t i = 0; i < samples.size(); ++i) {
    const std::optional<double> value = samples[i].value();
    if (not value) {
      continue;
    }
    // A value already packed means i > 0.
    if (not p.times.empty() and not joined(samples, steps, i - 1)) {
      p.ends.push_back(p.times.size());
      p.gaps.push_back(step_between(p.times.back(), times[i]));
    }
    p.times.push_back(times[i]);
    p.values.push_back(*value);
  }
  if (not p.times.empty()) {
    p.ends.push_back(p.times.size());
  }
  return p;
}

/// Runs::tree_ over `gaps`: empty without a gap.
std::vector<Duration> max_tree(std::span<const Duration> gaps) {
  if (gaps.empty()) {
    return {};
  }
  const std::size_t leaves = std::bit_ceil(gaps.size());
  std::vector<Duration> tree(2 * leaves, max_identity);
  std::ranges::copy(gaps, tree.begin() + static_cast<std::ptrdiff_t>(leaves));
  for (std::size_t i = leaves - 1; i >= 1; --i) {
    tree[i] = std::max(tree[2 * i], tree[(2 * i) + 1]);
  }
  return tree;
}

}  // namespace

Runs::Runs(std::vector<std::size_t> ends, std::span<const Duration> gaps)
    : ends_{std::move(ends)}, tree_{max_tree(gaps)} {
  assert(ends_.empty() ? gaps.empty() : gaps.size() + 1 == ends_.size());
  assert(ends_.empty() or ends_.front() > 0);
  assert(std::ranges::adjacent_find(ends_, std::greater_equal{}) ==
         ends_.end());
  assert(
      std::ranges::all_of(gaps, [](Duration g) { return g >= Duration{1}; }));
}

std::optional<RunIndex> Runs::run_of(std::size_t i) const noexcept {
  if (ends_.empty() or i >= ends_.back()) {
    return std::nullopt;
  }
  return RunIndex{static_cast<std::size_t>(std::ranges::distance(
      ends_.begin(), std::ranges::upper_bound(ends_, i)))};
}

RunIndex Runs::polyline_end(RunIndex first,
                            Duration join_below) const noexcept {
  const std::size_t j = std::to_underlying(first);
  assert(j < size());
  if (j + 1 >= size() or join_below <= Duration::zero()) {
    // The last run has no gap after it; and every gap is at least 1 ms, so
    // at or below zero the first gap ends the polyline (a fast path: the
    // search finds the same).
    return first;
  }
  // Up: from leaf j to the first subtree at or right of it whose largest
  // gap reaches join_below. Node 1 is the root, and a right child is odd.
  std::size_t node = leaves() + j;
  while (tree_[node] < join_below) {
    while (node % 2 == 1) {
      node /= 2;
      if (node == 0) {
        return RunIndex{size() - 1};  // no such gap: to the last run
      }
    }
    ++node;
  }
  // Down: the leftmost leaf of that subtree that reaches join_below. The
  // descent keeps tree_[node] >= join_below > 0 and padding leaves hold
  // zero, so the leaf is a real gap.
  while (node < leaves()) {
    node *= 2;
    if (tree_[node] < join_below) {
      ++node;
    }
  }
  return RunIndex{node - leaves()};
}

PlotSeries PlotSeries::make(const core::TimeSeries& s) {
  std::vector<Duration> steps = steps_of(s.times());
  Packed p = pack_runs(s, steps);
  // Two values are two samples, so there is a step. upper_median reorders
  // the steps: it is their last use.
  const std::optional<Duration> step =
      p.times.size() >= 2 ? upper_median(steps) : std::nullopt;
  Runs runs{std::move(p.ends), p.gaps};
  // The values came from Sample::value, finite by construction, as
  // MinMaxIndex::make asserts.
  MinMaxIndex index = MinMaxIndex::make(std::move(p.values));
  return PlotSeries{std::move(p.times), std::move(index), std::move(runs),
                    step};
}

}  // namespace mov::view
