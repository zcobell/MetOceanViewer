// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <functional>
#include <optional>

#include "mov/app/image_page.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/view/export.hpp"

/// What an export can be of (docs/chart-design.md §6.4): the Details chart's
/// station, or the comparison. Each is a chart, what a data file takes of it,
/// and what an image says of it.
namespace mov::app {

class Chart;
class CompareChartFeed;
class CompareFetch;
class CompareSet;

/// The Details chart as an export takes it: its series, which of them are
/// shown, its window and its station as `stations` hold it now. A station that
/// its catalog does not hold keeps its id alone (view::ExportStation). nullopt
/// for a chart without series, and for one of a project layer that is gone.
[[nodiscard]] std::optional<view::StationSnapshot> station_snapshot(
    const Chart& chart, StationSources stations);

/// The compare set's members, their data, and the chart of them. Each must
/// outlive what holds this.
struct ComparisonSources {
  const CompareSet& set;
  const CompareFetch& fetch;
  const CompareChartFeed& feed;
};

/// The comparison as an export takes it: the measure and the window of its
/// chart, and each member in its slot, with its data or why it has none.
[[nodiscard]] view::CompareSnapshot compare_snapshot(
    const ComparisonSources& comparison, StationSources stations);

/// One thing an export can be of, asked again whenever it is needed: what it
/// returns is as it is now.
struct ExportSource {
  /// What an image is of. It must outlive what holds this.
  const Chart& chart;
  /// nullopt when there is nothing at all.
  std::function<std::optional<view::ExportSnapshot>()> snapshot;
  /// What an image of `chart` says of it.
  std::function<PictureWords()> words;
};

/// `chart` is Details'. It and `stations` must outlive the source.
[[nodiscard]] ExportSource station_source(const Chart& chart,
                                          StationSources stations);
/// `comparison` and `stations` must outlive the source.
[[nodiscard]] ExportSource comparison_source(ComparisonSources comparison,
                                             StationSources stations);

}  // namespace mov::app
