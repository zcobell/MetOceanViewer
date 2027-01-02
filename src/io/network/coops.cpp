// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <expected>
#include <optional>

#include "../station_catalog_templates.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"

namespace mov::io {

using core::provider::Coops;

template class Catalog<Coops>;
template Chosen<Coops> choose_catalog(Catalog<Coops>,
                                      std::optional<Catalog<Coops>>);
template std::expected<Catalog<Coops>, RefreshRefused> accept_refresh(
    const Catalog<Coops>&, Catalog<Coops>);

}  // namespace mov::io
