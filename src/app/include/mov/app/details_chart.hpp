// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/model_comparison.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

/// How Details' chart goes from one display to the next (docs/chart-design.md
/// §6.2): what of the user's view of it a change concerns, and so what it
/// may take from them.
namespace mov::app {

/// What the Parameter field chose: a CO-OPS product, a USGS series or the
/// NDBC column shown (its quantity, so that picking the default column by
/// name changes nothing). Nothing for a project station, which has no menu,
/// and for a USGS site or a buoy without a series to show.
using ChartParameter = std::variant<std::monostate, core::coops::ProductChoice,
                                    core::usgs::ByParameter, core::QuantityId>;

/// All of a display that its chart's window and visibility depend on. The
/// units, the zone and the datum are not in it: they change what the
/// values read, not when they were measured nor which series there are.
struct ChartSubject {
  view::StationRef station;
  ChartParameter parameter;
  /// The Range field's setting, not its instants: "Last 24 hours" fetched
  /// again is the same range, moved. nullopt for a project station, whose
  /// series are whole whatever the range.
  std::optional<core::QueryRange> range;
  friend bool operator==(const ChartSubject&, const ChartSubject&) = default;
};

/// The subject of the display of `arrival`, whose series are `shown`.
[[nodiscard]] ChartSubject chart_subject(const Arrival& arrival,
                                         const view::DisplayedSeries& shown);

/// The last display on the chart, and how the user left it: as it is now, or
/// as it was when a fetch cleared it.
struct LastChart {
  ChartSubject subject;
  /// Its series. Shares them.
  ChartContent content;
  /// One flag of `visible` for each of the content's series.
  ChartState state;
};

/// What a display of `next`, with these `series`, does with the window and
/// the visibility after `last`:
///
/// | What changed                          | Window, keyed  | Visibility   |
/// |                                       | crosshair      |              |
/// |---------------------------------------|----------------|--------------|
/// | nothing, the units, zone or datum; a  | as it was      | as it was    |
/// | refresh; a cancelled or failed fetch  |                |              |
/// | the parameter, over the same range    | as it was      | each series' |
/// |                                       |                | first        |
/// | the range                             | the whole span | as it was    |
/// |                                       | and none       |              |
/// | the station; the parameter and the    | the whole span | each series' |
/// | range                                 | and none       | first        |
///
/// This is the function's truth table; docs/chart-design.md §6.2 lists the
/// causes a user knows.
/// "As it was" is per series, told by its station, role, quantity and label (a
/// run by its station, not by its layer's name): one that was not there before
/// starts as it does on a new chart. A window at its full span
/// stays at the full span of the new content.
///
/// The rule does not depend on whether a fetch has cleared the chart
/// meanwhile.
[[nodiscard]] ContentPolicy content_policy(const std::optional<LastChart>& last,
                                           const ChartSubject& next,
                                           std::span<const ChartSeries> series);

/// The series of `shown`, those of `arrival`, that a run's comparison is of, by
/// its place in DisplayedSeries::series: the first of that quantity. nullopt
/// for any station but a run's.
[[nodiscard]] std::optional<std::size_t> compared_series(
    const Arrival& arrival, const Displayed& shown);

/// The compared series of a run, and how it is drawn.
struct ComparedRun {
  std::size_t series;
  RunLook look;
};

/// What Details' chart is composed of.
struct ChartParts {
  /// The station's own series, with their debut.
  const ChartContent& own;
  /// Of a run's station.
  std::optional<ComparedRun> run;
  /// Beside them (ModelComparison::lines).
  std::vector<ChartSeries> lines;
  /// What the chart shows now, or last did.
  std::span<const ChartSeries> before;
  /// Of the station's own data, which the lines share that come with them; and
  /// of a line that comes later.
  std::optional<Debut> debut;
  Debut late;
};

/// The chart's content: the station's own series, then the lines. A run's
/// compared series stands for its run, in the look of its layer, whose name it
/// has only beside lines; alone it keeps its own. The color it has no use for
/// goes to the gauge's line, where that has none of its own
/// (SeriesRole::other). A line that was there `before` keeps its debut.
[[nodiscard]] ChartContent composed(ChartParts parts);

}  // namespace mov::app
