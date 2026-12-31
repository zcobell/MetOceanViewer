// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QDateTime>
#include <QString>
#include <QTimeZone>
#include <chrono>
#include <string>

#include "mov/core/time.hpp"
#include "mov/view/zone_offsets.hpp"

namespace mov::app {

/// The table reaches this much past the chart's span at each end, so that
/// it knows whether the chart's last hour is repeated just after it.
inline constexpr std::chrono::days zone_margin{1};

/// `zone`'s offsets and abbreviations over `span` and zone_margin either
/// side (docs/chart-design.md §5.5, K4), so its covers() holds the span: what
/// ChartContent::make asks for. Each setting has its clock_name.
///
/// Total. UTC for an invalid zone. A span with more changes than a table
/// holds (view::max_zone_transitions, some 5,000 years of daylight saving:
/// a file with nonsense times) gets the setting at its start throughout.
///
/// It reads the platform's zone rules, which took 0.03 ms for a year: run it
/// on the pool where the chart's content is made there (worded), since a
/// file's span can be of any length. CompareChartFeed runs it on the GUI
/// thread, seldom.
[[nodiscard]] view::ZoneOffsets zone_offsets(const QTimeZone& zone,
                                             core::TimeRange span);

/// What clocks set `offset` from UTC are called: `given`, the zone's
/// abbreviation as the platform has it, if it is one ("CST"), else offset_name.
/// Zones without an abbreviation are given a number by the tz database ("-03"),
/// and by Windows and macOS an offset in words of their own ("GMT-3") or the
/// zone's long name in the user's language, also for zones that have an
/// abbreviation elsewhere: only the user's country's are given (in American
/// English "CST", but not "JST" or "AEST"). UTF-8.
[[nodiscard]] std::string clock_name(const QString& given,
                                     std::chrono::seconds offset);
/// The same of the clock that `at` is read from.
[[nodiscard]] QString clock_name(const QDateTime& at);

/// An offset as a name: "UTC", "UTC−05:00", "UTC+05:45", and with seconds
/// where a historical one has them ("UTC−00:44:30"). UTF-8.
[[nodiscard]] std::string offset_name(std::chrono::seconds offset);

}  // namespace mov::app
