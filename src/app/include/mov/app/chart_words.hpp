// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLocale>
#include <QString>
#include <optional>
#include <string_view>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/view/time_ticks.hpp"
#include "mov/view/value_axis.hpp"
#include "mov/view/viewport.hpp"
#include "mov/view/zone_offsets.hpp"

/// The chart's words (docs/chart-design.md §5.5, §5.7, §7.1, §7.5): numbers in
/// a pane's notation, times in the display zone, both in the user's locale.
/// Every time goes through the ZoneOffsets table: no QTimeZone call per frame.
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

/// A time tick's label: "14:00", "01:00 CDT", "Nov 3", "Nov 2024", "2024".
[[nodiscard]] QString tick(const QLocale& locale, const view::TimeTick& tick,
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

/// The zone's names in the window, each once: "CST", "CST/CDT".
[[nodiscard]] QString zone_names(core::TimeRange window,
                                 const view::ZoneOffsets& zone);

/// Chart::description (view::chart_facts in words): "Observed from −0.12 m to
/// 1.25 m. Hidden: Residual. Dec 20, 2026, 12:00 CST to ...". Empty for a
/// chart without series.
[[nodiscard]] QString description(const QLocale& locale,
                                  const ChartContent& content,
                                  const std::vector<bool>& visible,
                                  core::TimeRange window);

[[nodiscard]] QString from_utf8(std::string_view text);

}  // namespace mov::app::chart_words
