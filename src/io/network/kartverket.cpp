// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#include "mov/core/provider/kartverket.hpp"

#include <expected>
#include <optional>

#include "../station_catalog_templates.hpp"
#include "mov/io/station_catalog.hpp"

namespace mov::io {

using core::provider::Kartverket;

template class Catalog<Kartverket>;
template Chosen<Kartverket> choose_catalog(Catalog<Kartverket>,
                                           std::optional<Catalog<Kartverket>>);
template std::expected<Catalog<Kartverket>, RefreshRefused> accept_refresh(
    const Catalog<Kartverket>&, Catalog<Kartverket>);

}  // namespace mov::io
