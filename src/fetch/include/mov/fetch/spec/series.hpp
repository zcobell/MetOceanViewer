// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// A provider's fetched value as plain series, for whatever shows or writes
// it (the CLI's outputs, the app's charts): one overload per value type of
// the provider specs, each taking the value apart by move.

#include <variant>
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/io/part.hpp"

namespace mov::fetch {

/// Instants by column, or one series of daily values (decision 34: daily
/// values are local calendar days, never instants).
using StationSeries =
    std::variant<std::vector<core::TimeSeries>, core::DailySeries>;

/// A CO-OPS value's columns: a series alone; a pair's observed then
/// predicted series; the half of a PartialPair that came; wind's speed,
/// direction and gust, in that order.
[[nodiscard]] std::vector<core::TimeSeries> series_of(coops::Result value);

/// An NDBC part's columns, in the part's (ColumnKey) order.
[[nodiscard]] std::vector<core::TimeSeries> series_of(io::Part part);

/// A USGS value: its instants as one column, or its daily values.
[[nodiscard]] StationSeries series_of(
    std::variant<core::TimeSeries, core::DailySeries> value);

}  // namespace mov::fetch
