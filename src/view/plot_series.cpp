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
#include <ranges>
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

/// Whether steps[k], between two neighbouring samples, breaks the line:
/// longer than gap_step_factor times the local step, the larger of the lower
/// medians of the up to gap_step_neighbours steps on either side.
bool breaks_between_rows(std::span<const Duration> steps,
                         std::size_t k) noexcept {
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

/// The usual interval: the median step between the values, the lower middle
/// of an even count; nullopt under usual_interval_steps of them.
std::optional<Duration> usual_interval(std::span<const Duration> steps) {
  if (steps.size() < usual_interval_steps) {
    return std::nullopt;
  }
  std::vector<Duration> buffer{steps.begin(), steps.end()};
  const auto middle =
      buffer.begin() + static_cast<std::ptrdiff_t>((buffer.size() - 1) / 2);
  std::ranges::nth_element(buffer, middle);
  return *middle;
}

/// How many steps from the start of `side`, up to sustained_steps, are like
/// `step`: within 1 / interval_jitter of it.
std::size_t like_steps(std::ranges::random_access_range auto side,
                       Duration step) noexcept {
  const auto nearest = side | std::views::take(sustained_steps);
  const auto unlike = std::ranges::find_if_not(nearest, [step](Duration other) {
    return std::max(step, other) - std::min(step, other) <=
           step / interval_jitter;
  });
  return static_cast<std::size_t>(unlike - nearest.begin());
}

/// The interval the station reported at around steps[k] of the steps between
/// the values: that of the sustained stretch the step lies in; else the
/// shortest of the stretches right beside it and the usual interval.
/// nullopt when there is none of them.
std::optional<Duration> interval_at(std::span<const Duration> steps,
                                    std::size_t k,
                                    std::optional<Duration> usual) noexcept {
  const Duration step = steps[k];
  const auto before = steps.first(k) | std::views::reverse;
  const auto after = steps.subspan(k + 1);
  if (like_steps(before, step) + 1 + like_steps(after, step) >=
      sustained_steps) {
    return step;
  }
  std::optional<Duration> interval = usual;
  const auto beside = [&interval](const auto& side) {
    if (not side.empty() and
        like_steps(side, side.front()) == sustained_steps) {
      const Duration longest =
          std::ranges::max(side | std::views::take(sustained_steps));
      interval = std::min(interval.value_or(longest), longest);
    }
  };
  beside(before);
  beside(after);
  return interval;
}

/// Whether steps[k], between two values around Missing samples, breaks the
/// line: longer than the interval there by more than 1 / interval_jitter of
/// it, or with no interval to judge it by.
bool breaks_at_missing(std::span<const Duration> steps, std::size_t k,
                       std::optional<Duration> usual) noexcept {
  const std::optional<Duration> interval = interval_at(steps, k, usual);
  return not interval or (steps[k] > *interval and
                          steps[k] - *interval > *interval / interval_jitter);
}

/// The value samples of a series.
struct Packed {
  std::vector<core::Time> times;
  std::vector<double> values;
};

Packed pack(const core::TimeSeries& s) {
  const std::span<const core::Sample> samples = s.samples();
  const auto value_count = static_cast<std::size_t>(
      std::ranges::count_if(samples, &core::Sample::is_value));
  Packed p;
  p.times.reserve(value_count);
  p.values.reserve(value_count);
  for (std::size_t i = 0; i < samples.size(); ++i) {
    if (const std::optional<double> value = samples[i].value()) {
      p.times.push_back(s.times()[i]);
      p.values.push_back(*value);
    }
  }
  return p;
}

/// Where the line breaks: the runs' ends and the gaps between them.
struct Breaks {
  std::vector<std::size_t> ends;
  std::vector<Duration> gaps;
};

/// The gap rule (K2) at each pair of successive values. `row_steps` are the
/// steps between all the samples, `value_steps` those between the values.
Breaks breaks_of(std::span<const core::Sample> samples,
                 std::span<const Duration> row_steps,
                 std::span<const Duration> value_steps) {
  // Without a Missing sample nothing asks for it.
  const std::optional<Duration> usual = samples.size() > value_steps.size() + 1
                                            ? usual_interval(value_steps)
                                            : std::nullopt;
  Breaks b;
  std::size_t packed = 0;    // values seen before sample i
  std::size_t previous = 0;  // the last of them, when there is one
  bool dry_between = false;
  for (std::size_t i = 0; i < samples.size(); ++i) {
    if (not samples[i].is_value()) {
      dry_between = dry_between or samples[i].is_dry();
      continue;
    }
    if (packed > 0) {
      const std::size_t k = packed - 1;  // the step from the previous value
      const bool breaks =
          previous + 1 == i
              ? breaks_between_rows(row_steps, previous)
              : dry_between or breaks_at_missing(value_steps, k, usual);
      if (breaks) {
        b.ends.push_back(packed);
        b.gaps.push_back(value_steps[k]);
      }
    }
    ++packed;
    previous = i;
    dry_between = false;
  }
  if (packed > 0) {
    b.ends.push_back(packed);
  }
  return b;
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

bool Runs::joined_before(std::size_t i, Duration join_below) const noexcept {
  const std::optional<RunIndex> run = run_of(i);
  if (i == 0 or not run) {
    return false;
  }
  // A run that starts at i > 0 is not the first, so a gap comes before it.
  return (*this)[*run].lo < i or
         gaps()[std::to_underlying(*run) - 1] < join_below;
}

std::optional<std::size_t> PlotSeries::nearest_on_line(
    core::Time at) const noexcept {
  const auto it = std::ranges::lower_bound(times_, at);
  const auto after = static_cast<std::size_t>(it - times_.begin());
  if (it != times_.end() and *it == at) {
    return after;
  }
  // Joined with nothing: only samples of one run are on one line.
  if (it == times_.end() or not runs_.joined_before(after, Duration::zero())) {
    return std::nullopt;
  }
  const std::size_t before = after - 1;
  return detail::distance(times_[after], at) <
                 detail::distance(times_[before], at)
             ? after
             : before;
}

PlotSeries PlotSeries::make(const core::TimeSeries& s) {
  std::vector<Duration> row_steps = steps_of(s.times());
  Packed p = pack(s);
  // Without a Missing or Dry sample the values' steps are the rows'.
  const bool all_values = p.times.size() == s.size();
  const std::vector<Duration> sparse_steps =
      all_values ? std::vector<Duration>{} : steps_of(p.times);
  const std::span<const Duration> value_steps{all_values ? row_steps
                                                         : sparse_steps};
  Breaks b = breaks_of(s.samples(), row_steps, value_steps);
  // Two values are two samples, so there is a step. upper_median reorders
  // the steps: it is their last use.
  const std::optional<Duration> step =
      p.times.size() >= 2 ? upper_median(row_steps) : std::nullopt;
  Runs runs{std::move(b.ends), b.gaps};
  // The values came from Sample::value, finite by construction, as
  // MinMaxIndex::make asserts.
  MinMaxIndex index = MinMaxIndex::make(std::move(p.values));
  return PlotSeries{std::move(p.times), std::move(index), std::move(runs),
                    step};
}

}  // namespace mov::view
