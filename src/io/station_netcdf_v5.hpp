// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The two halves of the v5 station netCDF reader (docs/station-netcdf.md
// section 12, the v5 column): opening a file (station_netcdf_open.cpp: the
// header, the structure, the CRS, the stations and the schema, all a catalog
// needs) and reading the samples of selected stations
// (station_netcdf_samples.cpp). Private to src/io/.

#pragma once

#include <cstddef>
#include <expected>
#include <optional>
#include <span>
#include <vector>

#include "mov/core/provider/usgs.hpp"
#include "mov/core/station_table.hpp"
#include "mov/io/error.hpp"
#include "mov/io/netcdf/file.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_netcdf.hpp"
#include "station_netcdf_shared.hpp"

namespace mov::io::detail::station_nc {

/// A data variable and its wet/dry status variable, if it has one.
struct DataVar {
  nc::VarInfo var;
  std::optional<nc::VarInfo> status;
};

/// The time variable, the layout it gives, and obs_count (incomplete).
struct Timing {
  nc::VarInfo time;
  StationNcLayout layout;
  nc::DimInfo sample;  // `time` or `obs`
  std::optional<nc::VarInfo> obs_count;
};

/// The instance variables found by name (SN 4.2).
struct Instances {
  nc::VarInfo name;
  nc::VarInfo lat;
  nc::VarInfo lon;
  std::optional<nc::VarInfo> provider;
};

/// The variables a daily file adds (SN 16): the bounds `time:bounds`
/// names, and the sublocations if it has them.
struct DailyVars {
  nc::VarInfo bounds;
  std::optional<nc::VarInfo> sublocation;
};

/// Which variable of the file is what.
struct Structure {
  std::vector<nc::VarInfo> vars;
  nc::DimInfo station;
  nc::VarInfo id;
  Instances instances;
  Timing timing;
  std::vector<DataVar> data;
};

using Sublocations = std::vector<std::optional<core::usgs::Sublocation>>;

/// What a daily file (SN 16) adds to its structure and catalog: its own
/// variables, the statistic of its days, and a sublocation per station (none
/// for an empty row or without a `sublocation` variable).
struct Daily {
  DailyVars vars;
  core::usgs::StatisticId statistic;
  Sublocations rows;
};

/// An opened file: its structure, the catalog (origin, stations with their
/// sample counts, schema), and for a daily file what it adds (the catalog's
/// V5Origin::daily is made from it).
struct Opened {
  Structure structure;
  StationNcCatalog catalog;
  std::optional<Daily> daily;
};

/// Whether the file holds days (SN 16), not instants.
[[nodiscard]] inline bool is_daily(const Opened& opened) noexcept {
  return opened.daily.has_value();
}

/// Everything but the samples, validated.
[[nodiscard]] std::expected<Read<Opened>, Error> open_v5(const nc::File& file,
                                                         const StopToken& stop);

/// The table of the stations `selected` (file indices, in the caller's order).
[[nodiscard]] std::expected<Read<core::StationTable>, Error> read_table(
    const nc::File& file, const Opened& opened,
    std::span<const std::size_t> selected, PaddingCheck padding,
    const StopToken& stop);

}  // namespace mov::io::detail::station_nc
