// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What `stations list` and `stations show` print (docs/cli.md). Pure.

#pragma once

#include <expected>
#include <span>
#include <string>

#include "mov/cli/network_command.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_catalog.hpp"

namespace mov::cli {

/// The entries in `format`:
///  - text: one line per station, `ID  LAT  LON  NAME`, aligned;
///  - csv: `id,name,latitude,longitude` and a row per station (RFC 4180
///    quoting);
///  - json: a catalog (docs/station-catalog.md) with `header` and these
///    entries, which a later `--catalog` reads.
/// The JSON's FormatError is format_station_catalog's.
template <io::CatalogProvider P>
[[nodiscard]] std::expected<std::string, io::FormatError> format_station_list(
    const io::CatalogHeader& header,
    std::span<const io::CatalogEntry<P>> entries, ListFormat format);

/// One station in `format`: text is its id, name, location, the days it
/// reports, and what it offers (CO-OPS: the products of `fetch coops` and
/// its datums; USGS: its series; NDBC: owner, program and platform); csv
/// is the list's row; json a one-station catalog.
template <io::CatalogProvider P>
[[nodiscard]] std::expected<std::string, io::FormatError> format_station_show(
    const io::CatalogHeader& header, const io::CatalogEntry<P>& entry,
    ListFormat format);

}  // namespace mov::cli
