// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What `stations list` and `stations show` print (docs/cli.md). Pure.

#pragma once

#include <expected>
#include <span>
#include <string>

#include "mov/cli/network_command.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_catalog.hpp"

namespace mov::cli {

/// P's types among `types` as their tokens in the type table's order,
/// separated by commas ("water_level,met"); empty for none.
template <io::CatalogProvider P>
[[nodiscard]] std::string types_text(core::TypeSet types);

/// The station's types (core::station_types) as types_text.
template <io::CatalogProvider P>
[[nodiscard]] std::string types_text(const io::CatalogEntry<P>& entry) {
  return types_text<P>(core::station_types(entry.caps));
}

/// Whether the station has any of `types`: what `stations list --type`
/// keeps.
template <io::CatalogProvider P>
[[nodiscard]] bool has_any_type(const io::CatalogEntry<P>& entry,
                                core::TypeSet types) {
  return not(core::station_types(entry.caps) & types).empty();
}

/// The entries in `format`:
///  - text: one line per station, `ID  LAT  LON  TYPES  NAME`, aligned
///    (TYPES is types_text, `-` for none);
///  - csv: `id,name,latitude,longitude,types` and a row per station
///    (RFC 4180 quoting, so several types are one quoted field);
///  - json: a catalog (docs/station-catalog.md) with `header` and these
///    entries, which a later `--catalog` reads. It has no types: they
///    follow from each station's capabilities, and the catalog format has
///    no member for them.
/// The JSON's FormatError is format_station_catalog's.
template <io::CatalogProvider P>
[[nodiscard]] std::expected<std::string, io::FormatError> format_station_list(
    const io::CatalogHeader& header,
    std::span<const io::CatalogEntry<P>> entries, ListFormat format);

/// One station in `format`: text is its id, name, location, the days it
/// reports, its types, and what it offers (CO-OPS: the products of `fetch
/// coops` and its datums; USGS: its series; NDBC: owner, program and
/// platform); csv is the list's row; json a one-station catalog.
template <io::CatalogProvider P>
[[nodiscard]] std::expected<std::string, io::FormatError> format_station_show(
    const io::CatalogHeader& header, const io::CatalogEntry<P>& entry,
    ListFormat format);

}  // namespace mov::cli
