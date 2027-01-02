// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What the station catalogs of all networks share
// (docs/providers-design.md section 7). A network's own instantiations are in
// network/<network>.cpp.

#include "mov/io/station_catalog.hpp"

#include <variant>

#include "mov/core/station.hpp"
#include "mov/core/time.hpp"

namespace mov::io {

core::DataSource source_of(const StationCatalog& catalog) {
  return std::visit([]<class P>(const Catalog<P>& /*c*/) { return P::source; },
                    catalog);
}

bool is_stale(const CatalogHeader& header, core::Time now) noexcept {
  return now - header.generated > catalog_max_age;
}

}  // namespace mov::io
