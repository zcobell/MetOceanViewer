// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <optional>
#include <span>
#include <vector>

#include "mov/core/time.hpp"
#include "mov/view/series_display.hpp"

/// Where the keyboard takes the crosshair (docs/chart-design.md sections 5.4
/// and 5.7).
namespace mov::view {

/// The times the keyboard's crosshair stops at, one after another: the stops
/// of one series, and past its ends those of others.
///
/// A series' stops are its samples, a Missing one only where the line is
/// broken: there the crosshair has a gap to tell of. Missing rows that the
/// line runs across (waves every 30 minutes in 10-minute rows) are none.
///
/// Before the first stop of the first series and after its last the path goes
/// on along the first of the others that has an earlier or a later one, and
/// past the end of that one along the next that goes further. So from the
/// last observation it leads into the prediction, and back the same way.
///
/// Times and not indices, since a time stays meaningful when the series are
/// replaced. A path is made for one key press and refers to the series.
class CursorPath {
 public:
  /// Along `series`, the first the one to follow, by their stops inside
  /// `within`, the chart's span: a series can have samples outside it.
  /// Precondition: no pointer is null, and what they point to outlives the
  /// path. O(series log samples).
  [[nodiscard]] static CursorPath along(
      std::span<const ShownSeries* const> series, core::TimeRange within);

  /// Without a stop: no series has a sample there.
  [[nodiscard]] bool empty() const noexcept { return legs_.empty(); }

  /// The stop nearest `at`, the earlier on a tie; nullopt when empty.
  [[nodiscard]] std::optional<core::Time> nearest(core::Time at) const;

  /// The stop `count` stops after `from` (before it when negative), stopping
  /// at the first and last. `from` need not be a stop: the first step goes to
  /// the next one that way. Zero gives nearest. nullopt when empty.
  /// O(|count| log samples), at most the path once.
  [[nodiscard]] std::optional<core::Time> step(core::Time from,
                                               int count) const;

  /// The stop nearest `from + by`, but at least one stop from `from` in by's
  /// direction, so a step shorter than the series' own still moves; it stops
  /// at the first and last. nullopt when empty.
  [[nodiscard]] std::optional<core::Time> step(core::Time from,
                                               core::Time::duration by) const;

 private:
  /// The stops of one series from `first` to `last`, both stops of it.
  struct Leg {
    const ShownSeries* series;
    core::Time first;
    core::Time last;
  };

  [[nodiscard]] std::optional<core::Time> after(core::Time t) const;
  [[nodiscard]] std::optional<core::Time> before(core::Time t) const;

  /// In time order, each after the one before.
  std::vector<Leg> legs_;
};

}  // namespace mov::view
