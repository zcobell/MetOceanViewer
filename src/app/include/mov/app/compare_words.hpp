// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLocale>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <cstddef>
#include <optional>
#include <span>

#include "mov/app/chart_content.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/core/time.hpp"
#include "mov/view/axis_key.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/query_state.hpp"

/// The compare panel's words (docs/chart-design.md §7.3): what a member's row
/// says, the card's title, and what is announced. Which state a member is in
/// is app::standing's.
namespace mov::app::compare_words {

/// "Observed", "Predicted", "Residual".
[[nodiscard]] QString measure_name(view::Measure measure);

/// What a member's row is about.
struct RowSubject {
  MemberStanding standing;
  /// The set's, which the peak is of; nullopt for one that fits no Time.
  std::optional<core::TimeRange> range;
  view::Measure measure;
  /// Its source's label: "NOAA CO-OPS".
  QString source;
  view::Published published;
  /// Whether the set's range goes on after today, where this station has no
  /// data (decision 121).
  bool cut_at_today;
  /// How far newer data are, while the ones from before are shown
  /// (CompareData::refreshing).
  std::optional<OnItsWay> refreshing;
  /// How the network was asked for newer data in vain, when the ones from
  /// before are shown (CompareData::not_refreshed).
  std::optional<Unanswered> not_refreshed;
  /// What its station no longer offers (Member::gone).
  std::optional<view::NoLongerOffered> gone;
};

/// What a row says besides its letter and name.
struct RowText {
  /// The second line, part by part: the source, and of a drawn line the datum
  /// and the interval; else `state`. A state that names the source stands for
  /// it, and so does how far newer data are.
  QStringList parts;
  /// The highest value, or a residual's largest, with the digits of its series;
  /// when (time_text); and which of the two it is ("peak", "largest"). Empty
  /// without a line.
  QString peak;
  QString peak_time;
  QString peak_word;
  /// Why there is no line, or not yet: "2 of 5 requests", "Sits out: no
  /// predictions"; empty with one.
  QString state;
  /// What to know about the line, or about its absence: "Predicted only", "No
  /// data after today", "Its values: Sep 10 – 14, 2008", "Not refreshed:
  /// Couldn't reach NOAA CO-OPS", "No longer offers NAVD88"; mostly empty.
  QString note;
};

/// `now` decides whether the peak's time needs its year (time_text).
[[nodiscard]] RowText row_text(const RowSubject& subject, const QLocale& locale,
                               const QTimeZone& zone, core::Time now);

/// "NOAA CO-OPS · MLLW · 6-min", "NDBC · Sits out: no predictions".
[[nodiscard]] QString second_line(const RowText& text);
/// "peak Sep 11, 19:00"; empty without a line.
[[nodiscard]] QString peak_line(const RowText& text);

/// A row in one sentence, for a screen reader: "B, Shell Beach LA, NOAA CO-OPS,
/// MLLW, 6-min, peak 1.06 m at Sep 11, 19:00, shown".
[[nodiscard]] QString row_sentence(const QString& letter, const QString& name,
                                   const RowText& text, bool shown,
                                   bool highlighted);

/// The card's title: the quantity when all lines share one pane ("Water
/// level"), else the measure; "Compare stations" for an empty set.
[[nodiscard]] QString card_title(const ChartContent& chart,
                                 view::Measure measure, std::size_t members);
/// The heading over the chart, which stands for its first pane's title: the
/// measure where the card has the quantity already, else that pane's quantity.
[[nodiscard]] QString chart_title(const ChartContent& chart,
                                  view::Measure measure);
/// The comparison in one line, for a title that has no other beside it: the
/// quantities of `panes`, panes of `chart` in overlay, and the measure. "Water
/// level · Observed", "Water level, Wind speed · Observed", "Water level ·
/// Observed minus predicted"; the measure alone without panes.
[[nodiscard]] QString heading(const ChartContent& chart,
                              std::span<const view::AxisGroup> panes,
                              view::Measure measure);
/// The first pane's unit line: "m above MLLW".
[[nodiscard]] QString unit_line(const ChartContent& chart);

/// "Saved Dec 20, 14:05": the comparison shows data of a session, the oldest of
/// them fetched at `fetched`.
[[nodiscard]] QString saved(core::Time fetched, const QLocale& locale,
                            const QTimeZone& zone, core::Time now);

/// "3 of 4 stations loaded": of `members`, those that answered.
[[nodiscard]] QString loaded(std::size_t answered, std::size_t members);

/// "1 of 3 stations not refreshed": so many of `members` show their data from
/// before, since a refresh brought them nothing.
[[nodiscard]] QString not_refreshed(std::size_t stations, std::size_t members);

/// "Refreshing 2 stations": newer data of so many are on their way.
[[nodiscard]] QString refreshing(std::size_t stations);

/// What stands in the chart's place while no member has a line.
[[nodiscard]] QString no_chart(bool loading);

/// "Pilots Station East added to compare as E", and "Pilots Station East is in
/// compare already, as E".
[[nodiscard]] QString added(const QString& station, const QString& letter);
[[nodiscard]] QString already_in(const QString& station, const QString& letter);
/// "Pilots Station East removed from compare".
[[nodiscard]] QString taken_out(const QString& station);
/// "5 stations removed from compare", of all that were in it, and "5 stations
/// back in compare" after an Undo.
[[nodiscard]] QString all_taken_out(std::size_t stations);
[[nodiscard]] QString all_back(std::size_t stations);
/// The Undo button's name, "Undo, bring back 5 stations".
[[nodiscard]] QString undo_name(std::size_t stations);
/// "fort.61.nc removed: 2 of its stations left compare".
[[nodiscard]] QString layer_left(const QString& layer, std::size_t members);
/// "Compare holds 6 stations".
[[nodiscard]] QString full();

}  // namespace mov::app::compare_words
