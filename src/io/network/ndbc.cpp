// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <expected>
#include <optional>

#include "../station_catalog_templates.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"

namespace mov::io {

using core::provider::Ndbc;

template class Catalog<Ndbc>;
template Chosen<Ndbc> choose_catalog(Catalog<Ndbc>,
                                     std::optional<Catalog<Ndbc>>);
template std::expected<Catalog<Ndbc>, RefreshRefused> accept_refresh(
    const Catalog<Ndbc>&, Catalog<Ndbc>);

}  // namespace mov::io
