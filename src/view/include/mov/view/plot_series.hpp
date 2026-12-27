// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/view/min_max_index.hpp"
#include "mov/view/time_steps.hpp"

/// A series as the chart draws it (docs/chart-design.md §5.1, K1, K2): its
/// value samples packed into contiguous arrays, the runs a line is drawn
/// through, and the gaps between them. Built once per displayed series on
/// the pool; decimation reads it on the GUI thread every frame.
namespace mov::view {

/// The gap rule (K2; PlotSeries states it in full). Between two neighboring
/// samples, both values, a step longer than `gap_step_factor` times the
/// local step breaks the line: the larger of the medians of the
/// `gap_step_neighbours` steps on each side.
inline constexpr std::int64_t gap_step_factor = 3;
inline constexpr std::size_t gap_step_neighbours = 8;
/// With Missing samples between two values, a step longer than the station's
/// interval there breaks the line. The numbers, from recorded series (§5.1):
/// - the usual interval, the median step between values, counts from 10
///   steps on: 24 hours of hourly values have 23, and in ten steps five lost
///   readings do not move it;
/// - another interval counts where 12 successive steps hold it. In the
///   recorded series no step lengthened by a loss had a like one beside it,
///   and an interval that replaced another held for 112 steps or more;
/// - a step within a quarter of another is like it. A lost reading makes a
///   step of twice the interval, so a quarter leaves room for uneven times;
///   it is also under one row for an interval of up to four rows, so that a
///   value one row late there breaks the line.
inline constexpr std::size_t usual_interval_steps = 10;
inline constexpr std::size_t sustained_steps = 12;
inline constexpr std::int64_t interval_jitter = 4;

/// A run's position among the runs of a PlotSeries: run 0, 1, ... Not an
/// index into the packed arrays, which stay std::size_t (and core::Window),
/// so the two cannot be swapped.
enum class RunIndex : std::size_t {};

/// The runs of a PlotSeries: maximal index ranges [lo, hi) of its packed
/// arrays through which one line is drawn, with the time gaps between
/// consecutive runs. Invariants (only PlotSeries::make builds one, and the
/// constructor asserts them): the runs are non-empty, sorted and disjoint,
/// and they cover the packed arrays, so run j is [ends()[j - 1], ends()[j])
/// with ends()[-1] taken as 0; there are size() - 1 gaps, each at least
/// 1 ms. A forward range of core::Window, one per run.
class Runs {
 public:
  /// Walks the runs in order, each as its core::Window.
  class Iterator {
   public:
    using value_type = core::Window;
    using difference_type = std::ptrdiff_t;

    Iterator() = default;
    [[nodiscard]] core::Window operator*() const noexcept {
      return {.lo = j_ == 0 ? 0 : ends_[j_ - 1], .hi = ends_[j_]};
    }
    Iterator& operator++() noexcept {
      ++j_;
      return *this;
    }
    Iterator operator++(int) noexcept {
      Iterator before = *this;
      ++j_;
      return before;
    }
    friend bool operator==(const Iterator& a, const Iterator& b) noexcept {
      return a.ends_.data() == b.ends_.data() and a.j_ == b.j_;
    }

   private:
    friend class Runs;
    Iterator(std::span<const std::size_t> ends, std::size_t j) noexcept
        : ends_{ends}, j_{j} {}

    std::span<const std::size_t> ends_;
    std::size_t j_ = 0;
  };

  /// No runs: the runs of a series without a value.
  Runs() = default;

  [[nodiscard]] std::size_t size() const noexcept { return ends_.size(); }
  [[nodiscard]] bool empty() const noexcept { return ends_.empty(); }

  [[nodiscard]] Iterator begin() const noexcept { return {ends_, 0}; }
  [[nodiscard]] Iterator end() const noexcept { return {ends_, size()}; }

  /// Run j as a window of packed indices. Precondition: j < size() (as for
  /// std::span; the hardened standard library checks it).
  [[nodiscard]] core::Window operator[](RunIndex j) const noexcept {
    return *Iterator{ends_, std::to_underlying(j)};
  }

  /// The runs' ends in CSR form: run j ends (exclusive) at ends()[j]. The
  /// last end is the number of packed samples.
  [[nodiscard]] std::span<const std::size_t> ends() const& noexcept {
    return ends_;
  }
  [[nodiscard]] std::span<const std::size_t> ends() const&& = delete;

  /// gaps()[j] is the time from run j's last sample to run j + 1's first,
  /// saturated (step_between). The leaves of the gap tree; no second copy.
  [[nodiscard]] std::span<const core::Time::duration> gaps() const& noexcept {
    if (tree_.empty()) {
      return {};
    }
    return std::span{tree_}.subspan(leaves(), size() - 1);
  }
  [[nodiscard]] std::span<const core::Time::duration> gaps() const&& = delete;

  /// The run that holds packed index i; nullopt when i is past the last
  /// sample. O(log size()).
  [[nodiscard]] std::optional<RunIndex> run_of(std::size_t i) const noexcept;

  /// The run that ends the polyline starting at run `first` when every gap
  /// shorter than `join_below` is joined (§5.2): the first run k >= first
  /// whose following gap is at least join_below, else the last run. The
  /// next polyline starts at the run after it. Precondition: first <
  /// size(). O(log size()), over a max tree of the gaps.
  [[nodiscard]] RunIndex polyline_end(
      RunIndex first, core::Time::duration join_below) const noexcept;

  /// Whether samples i - 1 and i lie on one polyline when every gap shorter
  /// than `join_below` is joined, as polyline_end joins them; false for
  /// i = 0 and past the last sample. O(log size()).
  [[nodiscard]] bool joined_before(
      std::size_t i, core::Time::duration join_below) const noexcept;

  friend bool operator==(const Runs&, const Runs&) = default;

 private:
  friend class PlotSeries;
  Runs(std::vector<std::size_t> ends,
       std::span<const core::Time::duration> gaps);

  [[nodiscard]] std::size_t leaves() const noexcept { return tree_.size() / 2; }

  std::vector<std::size_t> ends_;
  /// A max tree over the gaps, empty without one: tree_[leaves() + k] is
  /// gap k, every inner node i the larger of nodes 2i and 2i + 1, tree_[0]
  /// unused. Leaves past the last gap hold zero, max's identity over gaps
  /// of at least 1 ms, so every node is the largest of its real gaps.
  std::vector<core::Time::duration> tree_;
};

/// The index of the time nearest `at` within `tolerance` (|times[i] - at|
/// <= tolerance), the earlier one on a tie; nullopt when none is within it,
/// and for a negative tolerance. Precondition: `times` is strictly
/// increasing. Exact for every pair of times (detail::distance).
///
/// Given a TimeSeries' own times it finds Missing and Dry samples too, as the
/// chart's readout must (K21): PlotSeries::nearest, over the value samples
/// alone, would give a neighbor's value inside an outage.
[[nodiscard]] constexpr std::optional<std::size_t> nearest_time(
    std::span<const core::Time> times, core::Time at,
    core::Time::duration tolerance) noexcept {
  if (times.empty() or tolerance < core::Time::duration::zero()) {
    return std::nullopt;
  }
  // The one or two times around `at`, and the closer of them: ranges::min
  // returns the first of equals, the earlier.
  const auto after = std::ranges::lower_bound(times, at);
  const auto before = after == times.begin() ? after : std::ranges::prev(after);
  const auto later = after == times.end() ? before : after;
  const auto from_at = [at](auto it) { return detail::distance(*it, at); };
  const auto closest = std::ranges::min({before, later}, {}, from_at);
  if (from_at(closest) > static_cast<std::uint64_t>(tolerance.count())) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(closest - times.begin());
}

/// A series' value samples, packed for drawing: times() and values() hold
/// the value samples in order (Missing and Dry samples dropped), runs() the
/// line's runs and index() the extremes of any range of the values (K1),
/// which own them. A regular value: the default is the PlotSeries of an
/// empty series.
///
/// Gap rule (K2). Between two successive values:
/// - a Dry sample always breaks the line;
/// - with only Missing samples between them, the line breaks when the step
///   from value to value is longer than the station's interval there, by more
///   than 1 / interval_jitter of it. So a buoy that reports waves every 30
///   minutes in 10-minute rows draws a line, and one Missing reading in a
///   6-minute water level breaks it;
/// - with no sample between them, the line breaks when the step is longer
///   than gap_step_factor times the local step of all the samples, Missing
///   and Dry included.
///
/// The interval at a step between values is that of the sustained stretch
/// (sustained_steps like steps or more) the step lies in. A step in no such
/// stretch has the shortest of these: the intervals of the stretches right
/// beside it, and the usual interval of the whole series. The usual interval is
/// the median step between values, of usual_interval_steps or more; a series
/// with fewer has none, and every Missing sample breaks its line. Every second
/// reading lost for sustained_steps in a row, or one lost at a change so that
/// its step is the slower interval's, reads as an interval and is drawn through
/// (§5.1).
///
/// The local step is the larger of the medians of the gap_step_neighbours
/// steps before and after (fewer near the ends; one side alone when the
/// other has none; no break when neither has one). Each median of an even
/// count is its lower middle (the 1st of 2, the 4th of 8), so one outage
/// among the neighbors cannot raise the threshold and hide the next. The
/// larger of the two keeps a 60 to 15 minute cadence change inside one
/// series (USGS sites make them) from breaking the line at every step of the
/// minority cadence: one side of a change is pure. Nothing uses another
/// series' step.
class PlotSeries {
 public:
  PlotSeries() = default;

  /// Total below MinMaxIndex::max_size (2^32 - 1) value samples; past it
  /// MinMaxIndex::make throws std::length_error. O(n) for n samples: the steps
  /// are computed once, and once more between the values when some samples
  /// are not, whose median is one selection and whose stretches are looked
  /// at up to sustained_steps away; a row step within gap_step_factor times
  /// the smallest step on either side passes without a median, so medians of
  /// 8 are taken only near outages and cadence changes; one O(n) selection
  /// gives step(). Measured over 525,600 one-minute samples with the index
  /// included (Release, GCC 14, Xeon E5-2696 v4; the hidden benchmark in
  /// tests/view/bench_view.cpp): 7.7 ms regular (15 ns a sample),
  /// 15.4 ms with 0-693 ms jitter and 3 % ten-minute outages. Taking both
  /// medians at every step cost 44 and 115 ms before the index was added.
  [[nodiscard]] static PlotSeries make(const core::TimeSeries& s);

  /// The value samples' times, strictly increasing.
  [[nodiscard]] std::span<const core::Time> times() const& noexcept {
    return times_;
  }
  [[nodiscard]] std::span<const core::Time> times() const&& = delete;

  /// The value samples' values, finite, as long as times().
  [[nodiscard]] std::span<const double> values() const& noexcept {
    return index_.values();
  }
  [[nodiscard]] std::span<const double> values() const&& = delete;

  /// The extremes of any window of the packed values (MinMaxIndex::query),
  /// the decimation's index (§5.3).
  [[nodiscard]] const MinMaxIndex& index() const& noexcept { return index_; }
  [[nodiscard]] const MinMaxIndex& index() const&& = delete;

  [[nodiscard]] const Runs& runs() const& noexcept { return runs_; }
  [[nodiscard]] const Runs& runs() const&& = delete;

  /// The median step between the series' times (every sample counted, as
  /// for the gap rule; the upper middle of an even count, as
  /// median_step); nullopt when the series has fewer than two value
  /// samples, so there is no line to step along. The readout's tolerance
  /// and the viewport's minimum span use it (§5.4, §5.7).
  [[nodiscard]] std::optional<core::Time::duration> step() const noexcept {
    // Asked of the samples, not of step_ alone: a moved-from PlotSeries has
    // lost its samples but still holds its step.
    return size() >= 2 ? step_ : std::nullopt;
  }

  /// The packed index of the value sample nearest `at` within `tolerance`,
  /// the earlier on a tie; nullopt when none is within it, and for a
  /// negative tolerance (§5.7). An index into times() and values(), the
  /// only arrays it may index: Missing and Dry samples are not packed, so a
  /// time at one finds the nearest value, if that is within the tolerance.
  [[nodiscard]] std::optional<std::size_t> nearest(
      core::Time at, core::Time::duration tolerance) const noexcept {
    return nearest_time(times_, at, tolerance);
  }

  /// The packed index of the value sample nearest `at`, the earlier on a tie,
  /// when the line runs through `at`: at a value, or between two values of one
  /// run. nullopt in a gap, and before the first value and after the last.
  /// By the gap rule alone, so the answer is the same at every zoom: a gap
  /// that decimate joins because it is narrower than a column is still a gap.
  /// O(log size()).
  [[nodiscard]] std::optional<std::size_t> nearest_on_line(
      core::Time at) const noexcept;

  /// The number of value samples.
  [[nodiscard]] std::size_t size() const noexcept { return times_.size(); }
  [[nodiscard]] bool empty() const noexcept { return times_.empty(); }

  friend bool operator==(const PlotSeries&, const PlotSeries&) = default;

 private:
  PlotSeries(std::vector<core::Time> times, MinMaxIndex index, Runs runs,
             std::optional<core::Time::duration> step) noexcept
      : times_{std::move(times)},
        index_{std::move(index)},
        runs_{std::move(runs)},
        step_{step} {}

  std::vector<core::Time> times_;
  /// Holds the values: values() is index_.values(), as long as times_.
  MinMaxIndex index_;
  Runs runs_;
  std::optional<core::Time::duration> step_;
};

}  // namespace mov::view
