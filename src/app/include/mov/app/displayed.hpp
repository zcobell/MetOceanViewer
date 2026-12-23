// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <QTimeZone>
#include <cstdint>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include "mov/app/project_layer.hpp"
#include "mov/app/selection_fetch.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/view/display.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"

namespace mov::app {

/// A stat tile as the panel shows it.
struct StatText {
  /// "Peak observed", ...
  QString label;
  /// The value in its unit: "1.25 m".
  QString value;
  /// When it was measured, in the display zone; empty for the mean.
  QString when;
  /// The color of the series it is of: an index into Tokens.seriesColors
  /// (view::SeriesColor).
  int swatch = 0;
  friend bool operator==(const StatText&, const StatText&) = default;
};

/// What the Details panel shows of a fetched station's series
/// (docs/gui-design.md §4.4): view::display_series' result and its text.
/// Made on the pool by derive_display or worded and shared read-only.
struct Displayed {
  /// The series, their drawings and the tiles as values; never null. Shared
  /// by the displays that differ in the zone only.
  std::shared_ptr<const view::DisplayedSeries> derived;
  /// derived->tiles as text, with times in the display zone.
  std::vector<StatText> tile_texts;
  /// The chart's title, the first series' quantity: "Water level".
  QString title;
  /// Its unit line: "m above MLLW".
  QString unit_line;
  /// The footer's count and interval: "721 values · 6-min interval".
  QString summary;
};

/// A project station's series, in memory (docs/gui-design.md §4.7: a
/// project station's Details come from memory, with no fetch): the layer's
/// data, kept alive while shown, and the station's position in it.
struct ProjectSeries {
  std::shared_ptr<const ProjectLayerData> layer;
  std::uint32_t station;
  friend bool operator==(const ProjectSeries&, const ProjectSeries&) = default;
};

/// What Details displays: a fetch's series (shared read-only), or a
/// project station's. Cheap to copy.
using SeriesSource =
    std::variant<std::shared_ptr<const RawSeries>, ProjectSeries>;

/// What a fetch's display depends on besides its series: the unit system
/// and zone, and the NDBC column chosen, which the query holds with the
/// station (view::NdbcChoice) since it starts anew with each one.
/// Query::displayChanged signals a change of any of them.
struct DisplayInputs {
  view::DisplayChoice choice;
  /// The NDBC column chosen; nullopt for the default column (and for the
  /// other providers).
  std::optional<view::NdbcColumn> column;
  friend bool operator==(const DisplayInputs&, const DisplayInputs&) = default;
};

/// `query`'s display inputs.
[[nodiscard]] DisplayInputs display_inputs(const view::QueryState& query);

/// The part of DisplayInputs that the series depend on: all but the zone,
/// which only words them. All that derive_series is given besides the
/// source, so displays of one source with equal choices have equal
/// series and may share them.
struct SeriesChoice {
  core::UnitSystem units;
  std::optional<view::NdbcColumn> column;
  friend bool operator==(const SeriesChoice&, const SeriesChoice&) = default;
};

/// `inputs`' series choice.
[[nodiscard]] SeriesChoice series_choice(const DisplayInputs& inputs);

/// The series of `source` (never a null fetch) in `choice`'s unit system
/// and, for NDBC, its column (view::shown_column); never null. CPU work on
/// the series, their drawings (view::PlotSeries) included: run it on the
/// pool (§3.4 rule 1). It may throw only bad_alloc.
///
/// - CO-OPS: a series, an observed and predicted pair (with its residual),
///   the half of a pair that has data, or wind (speed, gust, direction).
///   A water level is the observed series, its prediction the predicted.
/// - USGS: the instantaneous series. A daily series shows nothing: the
///   Query tab offers continuous series only (§4.7).
/// - NDBC: the shown column; nothing when the result lacks it.
/// - A project station: each column of its table, a water level as observed
///   and its prediction as predicted (so a pair gets its residual), the
///   others as they are.
[[nodiscard]] std::shared_ptr<const view::DisplayedSeries> derive_series(
    const SeriesSource& source, const SeriesChoice& choice);

/// The display of `series` (never null), which it shares, with times in
/// `zone`. It reads the tiles and the counts, not the samples.
[[nodiscard]] Displayed worded(
    std::shared_ptr<const view::DisplayedSeries> series, const QTimeZone& zone);

/// The display of `source` in `inputs`, whose zone is `zone`: derive_series,
/// then worded. Run it on the pool.
[[nodiscard]] Displayed derive_display(const SeriesSource& source,
                                       const DisplayInputs& inputs,
                                       const QTimeZone& zone);

}  // namespace mov::app
