// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <vector>

#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"

/// A series as the chart draws it (docs/chart-design.md §5.1, K1, K2): its
/// value samples packed into contiguous arrays, the runs a line is drawn
/// through, and the gaps between them. Built once per displayed series on
/// the pool; decimation reads it on the GUI thread every frame.
namespace mov::view {

/// The gap rule (K2, provisional: Q2): a step longer than
/// `gap_step_factor` times the local step breaks the line, and the local
/// step is the larger of the medians of the `gap_step_neighbours` steps on
/// each side.
inline constexpr std::int64_t gap_step_factor = 3;
inline constexpr std::size_t gap_step_neighbours = 8;

/// The runs of a PlotSeries: maximal index ranges [lo, hi) of its packed
/// arrays through which one line is drawn, with the time gaps between
/// consecutive runs. Invariants (only PlotSeries::make builds one): the
/// runs are non-empty, sorted and disjoint, and they cover the packed
/// arrays, so run j is [ends()[j - 1], ends()[j]) with ends()[-1] taken as
/// 0; there are size() - 1 gaps, each at least 1 ms.
class Runs {
 public:
  /// No runs: the runs of a series without a value.
  Runs() = default;

  [[nodiscard]] std::size_t size() const noexcept { return ends_.size(); }
  [[nodiscard]] bool empty() const noexcept { return ends_.empty(); }

  /// Run j as a window of packed indices. Precondition: j < size() (as for
  /// std::span; the hardened standard library checks it).
  [[nodiscard]] core::Window operator[](std::size_t j) const noexcept {
    return {.lo = j == 0 ? 0 : ends_[j - 1], .hi = ends_[j]};
  }

  /// The runs' ends in CSR form: run j ends (exclusive) at ends()[j]. The
  /// last end is the number of packed samples.
  [[nodiscard]] std::span<const std::size_t> ends() const& noexcept {
    return ends_;
  }
  std::span<const std::size_t> ends() const&& = delete;

  /// gaps()[j] is the time from run j's last sample to run j + 1's first
  /// (saturated at Time::duration's maximum, which a step of 292 million
  /// years would pass).
  [[nodiscard]] std::span<const core::Time::duration> gaps() const& noexcept {
    return gaps_;
  }
  std::span<const core::Time::duration> gaps() const&& = delete;

  /// The run that holds packed index i; nullopt when i is past the last
  /// sample. O(log size()).
  [[nodiscard]] std::optional<std::size_t> run_of(std::size_t i) const noexcept;

  /// The first k >= j with gaps()[k] >= at_least: a polyline that starts at
  /// run j and joins every gap shorter than at_least ends at run k
  /// (§5.2). nullopt when there is no such gap, so the polyline runs to the
  /// last run, and when j has no gap after it. O(log size()), over a max
  /// tree of the gaps.
  [[nodiscard]] std::optional<std::size_t> next_gap_at_least(
      std::size_t j, core::Time::duration at_least) const noexcept;

  friend bool operator==(const Runs&, const Runs&) = default;

 private:
  friend class PlotSeries;
  Runs(std::vector<std::size_t> ends, std::vector<core::Time::duration> gaps);

  std::vector<std::size_t> ends_;
  std::vector<core::Time::duration> gaps_;
  /// A max tree over gaps_: tree_[leaves + k] is gaps_[k], every inner node
  /// i the larger of 2i and 2i + 1, tree_[0] unused. Leaves past the last
  /// gap hold zero, which no query reaches (it returns before looking for a
  /// gap of at most zero, and every gap is at least 1 ms).
  std::vector<core::Time::duration> tree_;
};

/// A series' value samples, packed for drawing: times() and values() hold
/// the value samples in order (Missing and Dry samples dropped; both break
/// the line anyway), runs() the line's runs. A regular value: the default
/// is the PlotSeries of an empty series.
///
/// Gap rule (K2): the line breaks between the series' samples i and i + 1
/// when either is not a value, or when their step is longer than
/// gap_step_factor times the local step. The local step is the larger of
/// the medians of the gap_step_neighbours steps before step i and the ones
/// after it (fewer near the ends; one side alone when the other has none;
/// no break by step when neither side has one). The median of an even count
/// is its upper middle. Steps are taken between the series' own times,
/// Missing and Dry samples included, since they mark its cadence; nothing
/// uses another series' step. The larger median keeps a 60 to 15 minute
/// cadence change inside one series (USGS sites make them) from breaking
/// the line at every step of the minority cadence.
///
/// MinMaxIndex (C3) joins as `index()` when C3 lands.
class PlotSeries {
 public:
  PlotSeries() = default;

  /// Total; O(n) for n samples (a median of at most 8 steps per step
  /// between two values, and one O(n) median for step()).
  [[nodiscard]] static PlotSeries make(const core::TimeSeries& s);

  /// The value samples' times, strictly increasing.
  [[nodiscard]] std::span<const core::Time> times() const& noexcept {
    return times_;
  }
  std::span<const core::Time> times() const&& = delete;

  /// The value samples' values, finite, as long as times().
  [[nodiscard]] std::span<const double> values() const& noexcept {
    return values_;
  }
  std::span<const double> values() const&& = delete;

  [[nodiscard]] const Runs& runs() const& noexcept { return runs_; }
  const Runs& runs() const&& = delete;

  /// The median step between the series' times (every sample counted, as
  /// for the gap rule); nullopt when the series has fewer than two value
  /// samples, so there is no line to step along. The readout's tolerance
  /// and the viewport's minimum span use it (§5.4, §5.7).
  [[nodiscard]] std::optional<core::Time::duration> step() const noexcept {
    return step_;
  }

  /// The number of value samples.
  [[nodiscard]] std::size_t size() const noexcept { return times_.size(); }
  [[nodiscard]] bool empty() const noexcept { return times_.empty(); }

  friend bool operator==(const PlotSeries&, const PlotSeries&) = default;

 private:
  std::vector<core::Time> times_;
  std::vector<double> values_;
  Runs runs_;
  std::optional<core::Time::duration> step_;
};

/// The index of the time nearest `at` within `tolerance` (|times[i] - at| <=
/// tolerance), the earlier one on a tie; nullopt when none is within it, and
/// for a negative tolerance. The readout's lookup (§5.7): it takes the
/// shown TimeSeries' times, so a Missing or Dry sample there reads as such.
/// Precondition: `times` is strictly increasing (a TimeSeries' times).
/// Exact for every pair of times: distances are taken in 64-bit unsigned
/// arithmetic, so far-apart times do not overflow.
[[nodiscard]] constexpr std::optional<std::size_t> nearest(
    std::span<const core::Time> times, core::Time at,
    core::Time::duration tolerance) noexcept {
  if (tolerance < core::Time::duration::zero()) {
    return std::nullopt;
  }
  // later - earlier for later >= earlier, exact modulo 2^64 and so exact.
  const auto distance = [](core::Time earlier, core::Time later) {
    return static_cast<std::uint64_t>(later.time_since_epoch().count()) -
           static_cast<std::uint64_t>(earlier.time_since_epoch().count());
  };
  const auto after = std::ranges::lower_bound(times, at);
  const auto index = [&](auto it) {
    return static_cast<std::size_t>(std::ranges::distance(times.begin(), it));
  };
  std::optional<std::size_t> best;
  std::uint64_t best_distance = 0;
  if (after != times.begin()) {
    best = index(std::ranges::prev(after));
    best_distance = distance(*std::ranges::prev(after), at);
  }
  if (after != times.end() and
      (not best or distance(at, *after) < best_distance)) {
    best = index(after);
    best_distance = distance(at, *after);
  }
  if (best and best_distance <= static_cast<std::uint64_t>(tolerance.count())) {
    return best;
  }
  return std::nullopt;
}

}  // namespace mov::view
