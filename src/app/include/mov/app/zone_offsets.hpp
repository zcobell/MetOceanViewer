// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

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
/// ChartContent::make asks for. Each setting has a name: the zone's
/// abbreviation, or offset_name where the platform gives none or a number
/// ("-03").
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

/// An offset as a name: "UTC", "UTC−05:00", "UTC+05:45", and with seconds
/// where a historical one has them ("UTC−00:44:30"). UTF-8.
[[nodiscard]] std::string offset_name(std::chrono::seconds offset);

}  // namespace mov::app
