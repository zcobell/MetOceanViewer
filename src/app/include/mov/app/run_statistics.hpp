// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QFuture>
#include <expected>
#include <memory>
#include <optional>
#include <vector>

#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/series_display.hpp"

/// The numbers of the comparison in Details, worked out off the GUI thread.
namespace mov::app {

/// A run's series, and what of the gauge it is compared with.
struct ComparedSeries {
  /// Null where they could not be made: then it has view::NoSeries.
  std::shared_ptr<const view::DisplayedSeries> run;
  view::ComparedWith against;
  friend bool operator==(const ComparedSeries&,
                         const ComparedSeries&) = default;
};

/// What the statistics are of. Series are told apart by who they are, not by
/// their values, so to compare two is cheap.
struct StatisticsSubject {
  /// The runs beside a gauge.
  struct AtGauge {
    /// Never null.
    std::shared_ptr<const view::DisplayedSeries> gauge;
    core::QuantityId quantity;
    std::vector<ComparedSeries> runs;
    friend bool operator==(const AtGauge&, const AtGauge&) = default;
  };

  /// Whose tiles are asked for: the station that is shown. Never null.
  std::shared_ptr<const view::DisplayedSeries> shown;
  /// nullopt for the tiles alone.
  std::optional<AtGauge> compared;
  core::TimeRange within;
  /// `within` is a part of the chart's time that the user looks at.
  bool is_window;
  friend bool operator==(const StatisticsSubject&,
                         const StatisticsSubject&) = default;
};

struct Statistics {
  /// Of each run at its own times, and at those that all have.
  std::vector<view::Comparison> each;
  std::vector<view::Comparison> at_same_times;
  /// How the heights of each run's measures are written: as the gauge's values
  /// that it is compared with, and as whole numbers where there are none.
  std::vector<view::LabelNotation> notations;
  /// view::tiles_of the shown station and of the gauge.
  std::vector<view::StatTile> tiles;
  std::vector<view::StatTile> gauge_tiles;
};

/// CPU work on every sample: run it on the pool.
[[nodiscard]] Statistics statistics_of(const StatisticsSubject& subject);

using StatisticsResult = std::expected<Statistics, fetch::Thrown>;
/// statistics_of on the global pool: never cancel it, drop a result no longer
/// wanted. The pool may be done before the caller attaches its then(), which
/// then runs inside that call.
[[nodiscard]] QFuture<StatisticsResult> statistics_on_pool(
    StatisticsSubject subject);

}  // namespace mov::app
