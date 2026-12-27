// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <expected>
#include <functional>
#include <optional>
#include <variant>

#include "mov/app/image_page.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/view/export.hpp"

class QObject;

/// What an export can be of (docs/chart-design.md §6.4): the Details chart's
/// station, or the comparison. Each is a chart, what a data file takes of it,
/// and what an image says of it.
namespace mov::app {

class Chart;
class CompareChartFeed;
class CompareFetch;
class CompareSet;
class Details;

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

/// No station is selected.
struct NothingSelected {
  friend constexpr bool operator==(NothingSelected, NothingSelected) = default;
};
/// The compared stations' data are in two systems of units
/// (CompareChartFeed::units_are_changing): a file of them would be of neither
/// the chart nor the setting.
struct UnitsChanging {
  friend constexpr bool operator==(UnitsChanging, UnitsChanging) = default;
};
/// The Details chart has series of several stations, and a file of it names one
/// (view::StationSnapshot).
struct SeveralStations {
  friend constexpr bool operator==(SeveralStations, SeveralStations) = default;
};
/// Why a source has nothing to export now, whatever is asked of it. NotReady
/// and NoSamples are the selected station's; a comparison says them of each
/// member (view::SkippedMember).
using NoSnapshot =
    std::variant<NothingSelected, view::NotReady, view::NoSamples,
                 UnitsChanging, SeveralStations>;

/// The Details chart as an export takes it: its series, which of them are
/// shown, its window and its station as `stations` hold it now. A station that
/// its catalog does not hold keeps its id alone (view::ExportStation).
/// NothingSelected for a chart without series, and for one of a project layer
/// that is gone; SeveralStations for one whose series have not all one owner.
[[nodiscard]] std::expected<view::StationSnapshot, NoSnapshot> station_snapshot(
    const Chart& chart, StationSources stations);

/// One thing an export can be of, asked again whenever it is needed: what it
/// returns is as it is now.
struct ExportSource {
  /// What an image is of. It must outlive what holds this.
  const Chart& chart;
  std::function<std::expected<view::ExportSnapshot, NoSnapshot>()> snapshot;
  /// What an image of `chart` says of it. Precondition: snapshot() gives one
  /// now that can be exported as an image.
  std::function<PictureWords()> words;
  /// Has `changed` called whenever what snapshot() or words() returns may
  /// differ, until `receiver` goes.
  std::function<void(QObject* receiver, std::function<void()> changed)>
      on_change;
};

/// The selected station with its chart. `details` and `stations` must outlive
/// the source.
[[nodiscard]] ExportSource station_source(Details& details,
                                          StationSources stations);
/// `comparison` and `stations` must outlive the source.
[[nodiscard]] ExportSource comparison_source(ComparisonSources comparison,
                                             StationSources stations);

}  // namespace mov::app
