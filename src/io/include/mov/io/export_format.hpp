// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The formats the series writers export, and which of them take daily
// values (decision 34): for a caller that picks the format at run time (the
// CLI's --format, the UI's format menu) and must refuse daily values to one
// that cannot hold them before it fetches anything, with
// FormatErrc::unsupported_cadence. Writing daily values to such a format
// does not compile (imeds.hpp).

#pragma once

#include <cstdint>

namespace mov::io {

enum class ExportFormat : std::uint8_t {
  station_netcdf,  // station_netcdf.hpp
  csv,             // csv_export.hpp
  imeds,           // imeds.hpp
  series_json,     // series_json.hpp
};

/// Whether `format` has a writer for daily values (DailyAtStation): every
/// one but IMEDS, whose rows are instants.
[[nodiscard]] constexpr bool accepts_daily(ExportFormat format) noexcept {
  switch (format) {
    case ExportFormat::station_netcdf:
    case ExportFormat::csv:
    case ExportFormat::series_json:
      return true;
    case ExportFormat::imeds:
      return false;
  }
  return false;
}

}  // namespace mov::io
