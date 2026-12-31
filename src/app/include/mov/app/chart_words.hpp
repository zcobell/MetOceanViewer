// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLocale>
#include <QString>
#include <QStringList>
#include <optional>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_readout.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/view/axis_key.hpp"
#include "mov/view/time_ticks.hpp"
#include "mov/view/value_axis.hpp"
#include "mov/view/viewport.hpp"
#include "mov/view/zone_offsets.hpp"

/// The chart's words (docs/chart-design.md §5.5, §5.7, §7.1, §7.5): numbers in
/// a pane's notation, times in the display zone, both in the user's locale.
/// Every time goes through the ZoneOffsets table: no QTimeZone call per frame.
/// All the words of a chart are here; which of them apply is decided by
/// make_drawing, make_readout and view::chart_facts.
///
/// A time of day that occurs twice, where clocks were set back, always says
/// which it is, by the zone's name or by the offset
/// (ZoneOffsets::names_tell_apart).
namespace mov::app::chart_words {

/// `value` as the notation writes it: "0.589", "1.25e-13".
[[nodiscard]] QString number(const QLocale& locale, double value,
                             view::LabelNotation notation);
/// The same with the unit's symbol: "0.589 m".
[[nodiscard]] QString quantity(const QLocale& locale, double value,
                               view::LabelNotation notation,
                               const std::optional<core::Unit>& unit);

/// What a series is called where only words tell the series apart: its label,
/// "Observed", or in compare its station's letter with it, "A Pensacola".
[[nodiscard]] QString name(const ChartSeries& series);
/// `value`, a text, with the datum that `series` is measured from, when the
/// chart compares stations: "0.589 m MLLW". Each of them has its own; a
/// station's own chart names the one of all its series once, over the pane.
[[nodiscard]] QString with_datum(const ChartSeries& series,
                                 const QString& value);

/// A time tick's label: "14:00", "01:00 CDT", "Nov 3", "Nov 2024", "2024".
[[nodiscard]] QString tick(const QLocale& locale, const view::TimeTick& tick,
                           const view::ZoneOffsets& zone);

/// Texts as wide as any tick(), by kind, in a chart over `span`; nullopt for
/// none yet.
[[nodiscard]] TimeLabelSamples widest_ticks(
    const QLocale& locale, const std::optional<core::TimeRange>& span,
    const view::ZoneOffsets& zone);

enum class Year : bool { left_out, named };

/// "Dec 21, 20:54 CST", or "Dec 21, 2026, 20:54 CST".
[[nodiscard]] QString moment(const QLocale& locale, core::Time at,
                             const view::ZoneOffsets& zone, Year year);

/// The window for the zoom pill, to the minute: "Dec 21, 06:00 – 14:00" within
/// a day, "Dec 21, 06:00 to Dec 22, 02:00", and for whole days "Dec 3 to
/// Dec 4", the last day included ("Dec 3" for one). Years only when the two
/// ends as written differ in theirs.
[[nodiscard]] QString window(const QLocale& locale, core::TimeRange window,
                             const view::ZoneOffsets& zone);
/// "Dec 21, 2026, 06:00 CST to Dec 22, 2026, 02:00 CST".
[[nodiscard]] QString window_in_full(const QLocale& locale,
                                     core::TimeRange window,
                                     const view::ZoneOffsets& zone);

/// Whether a moment in `range` needs its year: when the range's ends fall in
/// different ones.
[[nodiscard]] Year year_for(core::TimeRange range,
                            const view::ZoneOffsets& zone);

/// The zone's names in the window, each once: "CST", "CST/CDT", and
/// "UTC−03/−04" where it has offsets alone.
[[nodiscard]] QString zone_names(core::TimeRange window,
                                 const view::ZoneOffsets& zone);

/// A pane's title, from its axis' quantity, so that a pane of a prediction
/// alone is still "Water level"; "Residual" for differences; its first series'
/// label for a quantity without a name of its own.
[[nodiscard]] QString pane_title(const ChartContent& content,
                                 const view::AxisGroup& pane);
/// The title of a compared station's own pane: "A · Pensacola", since the
/// chart's head names the quantity; "A · Water level · Pensacola" while the
/// chart has several. The name is last: it is what a narrow pane cuts.
/// Precondition: `pane` is of the stacked layout and its series have a letter.
[[nodiscard]] QString station_pane_title(const ChartContent& content,
                                         const view::AxisGroup& pane);
/// What a pane without a value says: "No observations yet"; "No values in this
/// range" of the whole span; "No values here" of a zoomed window.
[[nodiscard]] QString nothing_observed_yet();
[[nodiscard]] QString no_values_in_range();
[[nodiscard]] QString no_values_here();
/// What the table says without a row when no series is shown, and when its rows
/// could not be made.
[[nodiscard]] QString every_series_hidden();
[[nodiscard]] QString no_table();
/// "Now": the label of the line at now.
[[nodiscard]] QString now();

/// "1.25 m at 12:40": a value read from the line at the crosshair `from`, with
/// the time `at` of its sample, and its date when that is not the crosshair's.
/// `value` alone when the two times read the same.
[[nodiscard]] QString value_at(const QLocale& locale, const QString& value,
                               core::Time at, core::Time from,
                               const view::ZoneOffsets& zone);
/// A series under the crosshair, for the readout: `value`, "Missing", "Dry" or
/// "—"; empty without a crosshair.
[[nodiscard]] QString reading(ReadoutState state, const QString& value);
/// The same in a sentence, after the series' `name`: "Observed 0.589 m",
/// "A Pensacola missing".
[[nodiscard]] QString spoken(const QString& name, ReadoutState state,
                             const QString& value);

/// What is read at a time, in a sentence: "Dec 21, 20:54 CST: Observed
/// 0.589 m, Predicted missing"; the time alone when nothing is.
[[nodiscard]] QString spoken_at(const QString& time, const QStringList& read);

/// Chart::description (view::chart_facts in words): "Observed from -0.12 m to
/// 1.25 m. Hidden: Residual. Dec 20, 2026, 12:00 CST to ...". Empty for a
/// chart without series. Of compared stations: "A Pensacola from -0.12 m to
/// 1.25 m MLLW." `visible` has one entry for each of the content's series.
[[nodiscard]] QString description(const QLocale& locale,
                                  const ChartContent& content,
                                  const std::vector<bool>& visible,
                                  core::TimeRange window);

}  // namespace mov::app::chart_words
