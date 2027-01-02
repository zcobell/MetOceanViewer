// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <expected>
#include <optional>

#include "../station_catalog_templates.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"

namespace mov::io {

using core::provider::Usgs;

template class Catalog<Usgs>;
template Chosen<Usgs> choose_catalog(Catalog<Usgs>,
                                     std::optional<Catalog<Usgs>>);
template std::expected<Catalog<Usgs>, RefreshRefused> accept_refresh(
    const Catalog<Usgs>&, Catalog<Usgs>);

}  // namespace mov::io
