// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <QTimeZone>
#include <optional>
#include <vector>

#include "mov/app/selection_fetch.hpp"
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
/// Made on the pool by derive_display and shared read-only.
struct Displayed {
  /// The series and tiles as values.
  view::DisplayedSeries derived;
  /// derived.tiles as text.
  std::vector<StatText> tile_texts;
  /// The chart's title, the first series' quantity: "Water level".
  QString title;
  /// Its unit line: "m above MLLW".
  QString unit_line;
  /// The footer's count and interval: "721 values · 6-min interval".
  QString summary;
};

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

/// The display of `raw` in `inputs`' unit system and, for NDBC, its column
/// (view::shown_column), with times in `zone`, the zone of
/// `inputs.choice`. CPU work on the series:
/// run it on the pool (§3.4 rule 1). It may throw only bad_alloc.
///
/// - CO-OPS: a series, an observed and predicted pair (with its residual),
///   the half of a pair that has data, or wind (speed, gust, direction).
///   A water level is the observed series, its prediction the predicted.
/// - USGS: the instantaneous series. A daily series shows nothing: the
///   Query tab offers continuous series only (§4.7).
/// - NDBC: the shown column; nothing when the result lacks it.
[[nodiscard]] Displayed derive_display(const RawSeries& raw,
                                       const DisplayInputs& inputs,
                                       const QTimeZone& zone);

}  // namespace mov::app
