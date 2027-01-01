// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLocale>
#include <QString>
#include <QTimeZone>
#include <chrono>
#include <expected>
#include <optional>
#include <span>

#include "mov/app/range_field.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/value_axis.hpp"

/// The words of the comparison of runs with a gauge: the numbers of its table,
/// why a run has none, and what is said of a peak that was not observed.
namespace mov::app::comparison_words {

/// How times are told: in the display zone, with their year where that is
/// another than now's.
struct Times {
  QTimeZone zone;
  core::Time now;
};

/// The days of `span`, the last sample's too: "Sep 12 – 16".
[[nodiscard]] QString days(const view::TimeSpan& span, const Times& times,
                           Years years);

/// "+0.03 m", "−0.16 m"; "0.00 m" for one that rounds to it.
[[nodiscard]] QString signed_quantity(const QLocale& locale, double value,
                                      view::LabelNotation notation,
                                      const core::Unit& unit);
/// "0.99" with `decimals`; "—" for a measure that does not exist.
[[nodiscard]] QString ratio(const QLocale& locale, std::optional<double> value,
                            int decimals);
/// "38 min", "1 h 30 min", "2 h": to the minute, one at least. Precondition:
/// `time` is not negative.
[[nodiscard]] QString duration(std::chrono::milliseconds time);
/// "Sep 1, 1996 to May 4, 2010", "from Sep 1, 1996 on", "until May 4, 2010":
/// the days that a list has of a series.
[[nodiscard]] QString days_listed(const QLocale& locale,
                                  const core::ValidRange& days);
/// "43 m", "1.2 km": metric in any units, as the tolerance is.
[[nodiscard]] QString distance(const QLocale& locale, core::Length length);

/// The model's peak against the observed one.
struct PeakNumbers {
  /// "−0.21 m".
  QString height;
  /// "1 h 30 min late", "within 30 min".
  QString timing;
  friend bool operator==(const PeakNumbers&, const PeakNumbers&) = default;
};
/// Those, or why there are none: "not observed".
using PeakText = std::expected<PeakNumbers, QString>;
[[nodiscard]] PeakText peak(const QLocale& locale, const view::Compared& run,
                            view::LabelNotation notation);

/// What a file says of the run's peak beside its numbers: why there are none,
/// or that the run has a higher value more than peak_reach away. Empty for
/// nothing to say.
[[nodiscard]] QString peak_remark(const view::Compared& run);

/// A run's measures, wherever they are read.
struct MeasureTexts {
  /// "1,017".
  QString count;
  QString bias;
  QString rmse;
  /// With two decimals, for a table with little room.
  QString r_squared;
  PeakText peak;
  friend bool operator==(const MeasureTexts&, const MeasureTexts&) = default;
};
/// `notation` is that of the observed values.
[[nodiscard]] MeasureTexts measures(const QLocale& locale,
                                    const view::Compared& run,
                                    view::LabelNotation notation);
/// Why no run has measures: what stopped the work on them.
[[nodiscard]] QString no_measures(fetch::Thrown why);

/// What a tile of the gauge's highest value is called beside runs, "Highest
/// observed" or "Predicted": of `quantity` it can be the lowest one
/// (core::peak_is_lowest). nullopt for any other tile.
[[nodiscard]] std::optional<QString> label_of_highest(
    view::TileKind kind, view::SeriesRole role,
    const core::QuantityId& quantity);

/// Who is compared, for a sentence about why they are not.
struct Who {
  QString run;
  QString gauge;
  std::optional<core::VerticalDatum> run_datum;
  std::optional<core::VerticalDatum> gauge_datum;
};
/// Why a run has no measures: "The datum of Fine mesh is not stated.".
[[nodiscard]] QString not_compared(const view::NotCompared& why, const Who& who,
                                   const Times& times);

/// A run's peak, for the note under the table.
struct PeakOf {
  QString run;
  core::PeakResult peak;
  core::Unit unit;
};
/// What the user cannot see from a withheld peak: "Observations stop Sep 16,
/// 05:36, before the runs' highest values: 2.31 m at 08:30 and 1.82 m at
/// 09:00."; and where a run has a higher value more than peak_reach away. Empty
/// for nothing to say. `lowest`: the peaks are the lowest values, as an air
/// pressure's are.
[[nodiscard]] QString note(const QLocale& locale, std::span<const PeakOf> runs,
                           view::LabelNotation notation, bool lowest,
                           const Times& times);

/// "43 m away", "up to 43 m away" where the runs' stations differ; `on` is the
/// datum of the heights: "43 m away · on NAVD88".
[[nodiscard]] QString where(const QLocale& locale,
                            std::span<const core::Length> distances,
                            std::optional<core::VerticalDatum> on);

}  // namespace mov::app::comparison_words
