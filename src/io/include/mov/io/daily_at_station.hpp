// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What the export writers take beside core's series: a station's daily
// values with the sensor they measure, and the sensor of a column of a
// table (the USGS sublocation, decision 37), which neither DailySeries nor
// StationTable carries. The station netCDF, CSV, IMEDS and series JSON
// writers share them. They live in io, not core: they are the writers'
// input shape, and no core operation takes them.

#pragma once

#include <optional>

#include "mov/core/daily_series.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"

namespace mov::io {

/// A station's daily values (decision 34), and the sensor of the site they
/// measure when it is not the main one (the USGS sublocation, decision 37),
/// which a DailySeries does not carry.
struct DailyAtStation {
  core::FileStation station;
  core::DailySeries data;
  std::optional<core::usgs::Sublocation> sublocation{};
  friend bool operator==(const DailyAtStation&,
                         const DailyAtStation&) = default;
};

/// The sensor one column of one station of a table measures (the USGS
/// sublocation, decision 37), which a StationTable does not carry.
struct ColumnSublocation {
  core::StationIndex station;
  core::ColumnIndex column;
  core::usgs::Sublocation sublocation;
  friend bool operator==(const ColumnSublocation&,
                         const ColumnSublocation&) = default;
};

}  // namespace mov::io
