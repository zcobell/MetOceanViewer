// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLocale>
#include <QString>
#include <QTimeZone>
#include <cstddef>
#include <optional>
#include <span>

#include "mov/app/chart_content.hpp"
#include "mov/app/compare_fetch.hpp"
#include "mov/view/axis_key.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/coops_menus.hpp"

/// The compare panel's words (docs/chart-design.md §7.3): what a member's row
/// says, the card's title, and what is announced. Which state a member is in
/// is app::row's.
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
};

/// What a row says besides its letter and name.
struct RowText {
  /// "NOAA CO-OPS · MLLW · 6-min": the datum and the interval are the drawn
  /// line's, so without a line only the source is there.
  QString detail;
  /// The highest value, or a residual's largest, and when; empty without a
  /// line.
  QString peak;
  QString peak_time;
  /// Why there is no line, or not yet: "2 of 5 requests", "Sits out: no
  /// predictions"; empty with one.
  QString state;
  /// What to know about the line, or about its absence: "Predicted: no
  /// observations", "No data after today"; mostly empty.
  QString note;
};

[[nodiscard]] RowText row_text(const RowSubject& subject, const QLocale& locale,
                               const QTimeZone& zone);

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

/// "3 of 4 stations loaded": of `members`, those that answered.
[[nodiscard]] QString loaded(std::size_t answered, std::size_t members);

/// What stands in the chart's place while no member has a line.
[[nodiscard]] QString no_chart(bool loading);

/// "Pilots Station East added to compare as E", and "Pilots Station East is in
/// compare already, as E".
[[nodiscard]] QString added(const QString& station, const QString& letter);
[[nodiscard]] QString already_in(const QString& station, const QString& letter);
/// "Shell Beach loaded".
[[nodiscard]] QString arrived(const QString& station);
/// "fort.61.nc removed: 2 of its stations left compare".
[[nodiscard]] QString layer_left(const QString& layer, std::size_t members);
/// "Compare holds 6 stations".
[[nodiscard]] QString full();

}  // namespace mov::app::compare_words
