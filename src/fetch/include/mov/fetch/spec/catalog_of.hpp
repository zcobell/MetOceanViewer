// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <expected>
#include <string>
#include <utility>
#include <vector>

#include "mov/fetch/error.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read.hpp"
#include "mov/io/station_catalog.hpp"

namespace mov::fetch::catalog {

/// The catalog of entries under a header: Catalog::make, a repeated station
/// FormatError duplicate_station_id (subject: the id).
template <io::CatalogProvider P>
[[nodiscard]] std::expected<io::Read<io::Catalog<P>>, Error> catalog_of(
    const io::CatalogHeader& header,
    io::Read<std::vector<io::CatalogEntry<P>>> entries) {
  auto catalog = io::Catalog<P>::make(header, std::move(entries.value));
  if (not catalog) {
    return std::unexpected{Error{
        io::FormatError{.code = io::FormatErrc::duplicate_station_id,
                        .subject = std::string{catalog.error().id.value()}}}};
  }
  return io::Read<io::Catalog<P>>{.value = *std::move(catalog),
                                  .warnings = std::move(entries.warnings)};
}

}  // namespace mov::fetch::catalog
