// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/decimate.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/view/column_grid.hpp"
#include "mov/view/min_max_index.hpp"
#include "mov/view/plot_series.hpp"

namespace mov::view {

namespace {

using Duration = core::Time::duration;

/// A gap the line breaks at: its width, and the packed index of the first
/// sample after it.
struct Cut {
  Duration width;
  std::size_t at;
};

/// Whether samples i - 1 and i are on one polyline when gaps shorter than
/// `join_below` are joined; false before the first sample and after the
/// last.
bool joined_before(const Runs& runs, std::size_t i,
                   Duration join_below) noexcept {
  const std::optional<RunIndex> run = runs.run_of(i);
  if (i == 0 or not run) {
    return false;
  }
  // A run that starts at i > 0 is not the first, so a gap comes before it.
  return runs[*run].lo < i or
         runs.gaps()[std::to_underlying(*run) - 1] < join_below;
}

/// The gaps of at least `join_below` between the samples [shown.lo,
/// shown.hi), in time order: a walk from polyline to polyline over the gap
/// tree. `most` sizes the reservation: the grid's columns bound the count, as
/// no column holds two of them.
std::vector<Cut> cuts_in(const Runs& runs, core::Window shown,
                         Duration join_below, std::size_t most) {
  std::vector<Cut> cuts;
  if (shown.lo >= shown.hi) {
    return cuts;
  }
  const std::optional<RunIndex> first = runs.run_of(shown.lo);
  const std::optional<RunIndex> last = runs.run_of(shown.hi - 1);
  assert(first and last);  // both are packed samples
  if (first == last) {
    return cuts;
  }
  cuts.reserve(
      std::min(most, std::to_underlying(*last) - std::to_underlying(*first)));
  for (RunIndex k = runs.polyline_end(*first, join_below); k < *last;
       k = runs.polyline_end(RunIndex{std::to_underlying(k) + 1}, join_below)) {
    const std::size_t j = std::to_underlying(k);
    cuts.push_back({.width = runs.gaps()[j], .at = runs.ends()[j]});
  }
  return cuts;
}

/// Gaps shorter than this are joined once the cap has acted: `join_below`,
/// or with max_polylines cuts or more, just above the width of the
/// max_polylines-th widest, so that fewer than max_polylines are wider.
Duration capped_limit(std::span<const Cut> cuts, Duration join_below) {
  if (cuts.size() < max_polylines) {
    return join_below;
  }
  std::vector<Duration> widths(cuts.size());
  std::ranges::transform(cuts, widths.begin(), &Cut::width);
  const auto last = widths.begin() + std::ptrdiff_t{max_polylines - 1};
  std::ranges::nth_element(widths, last, std::ranges::greater{});
  // No overflow: max_polylines gaps at least this wide fit in Time.
  return *last + Duration{1};
}

/// Collects a series' points polyline by polyline.
class Pen {
 public:
  Pen(const PlotSeries& series, std::size_t points, std::size_t polylines)
      : times_{series.times()}, index_{&series.index()} {
    out_.points.reserve(points);
    out_.ends.reserve(polylines);
    out_.markers.reserve(polylines);
  }

  /// Sample i, on the current polyline.
  void sample(std::size_t i) {
    out_.points.push_back({.t = times_[i], .v = index_->values()[i]});
  }

  /// The samples [lo, hi) of one column on the current polyline: the first,
  /// the extremes and the last, each once.
  void column(std::size_t lo, std::size_t hi) {
    const std::optional<Extrema> e = index_->query({.lo = lo, .hi = hi});
    if (not e) {
      return;  // empty
    }
    const auto [early, late] = std::ranges::minmax({e->min, e->max});
    sample(lo);
    if (early > lo) {
      sample(early);
    }
    if (late > early) {
      sample(late);
    }
    if (hi - 1 > late) {
      sample(hi - 1);
    }
  }

  /// Ends the current polyline: a line, a marker when it has one point, or
  /// nothing when it has none.
  void lift() {
    const std::size_t start = out_.ends.empty() ? 0 : out_.ends.back();
    const std::size_t count = out_.points.size() - start;
    if (count == 1) {
      out_.markers.push_back(out_.points.back());
      out_.points.pop_back();
    } else if (count > 1) {
      out_.ends.push_back(out_.points.size());
    }
  }

  [[nodiscard]] Decimated take() && { return std::move(out_); }

 private:
  std::span<const core::Time> times_;
  const MinMaxIndex* index_;
  Decimated out_;
};

}  // namespace

Decimated decimate(const PlotSeries& series, const ColumnGrid& grid) {
  const std::vector<std::size_t> edges = grid.sample_edges(series.times());
  const core::Window shown{.lo = edges.front(), .hi = edges.back()};
  const Runs& runs = series.runs();
  const Duration q = grid.column_duration();
  std::vector<Cut> cuts = cuts_in(runs, shown, q, grid.size());
  const Duration limit = capped_limit(cuts, q);
  if (limit > q) {
    std::erase_if(cuts, [limit](const Cut& c) { return c.width < limit; });
  }

  Pen pen{series, std::min(4 * grid.size(), shown.hi - shown.lo) + 2,
          cuts.size() + 1};
  if (joined_before(runs, shown.lo, limit)) {
    pen.sample(shown.lo - 1);
  }
  // Two sorted sequences of boundaries, the columns' edges and the cuts,
  // merged: each piece between two of them is one column of one polyline.
  auto cut = cuts.cbegin();
  std::size_t from = shown.lo;
  for (const std::size_t edge : std::span{edges}.subspan(1)) {
    for (; cut != cuts.cend() and cut->at < edge; ++cut) {
      pen.column(from, cut->at);
      pen.lift();
      from = cut->at;
    }
    pen.column(from, edge);
    from = edge;
  }
  if (joined_before(runs, shown.hi, limit)) {
    pen.sample(shown.hi);
  }
  pen.lift();
  return std::move(pen).take();
}

}  // namespace mov::view
