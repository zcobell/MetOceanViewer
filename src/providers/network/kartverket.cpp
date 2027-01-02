// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#include "mov/core/provider/kartverket.hpp"

#include <QFuture>
#include <expected>
#include <memory>

#include "../catalog_templates.hpp"
#include "../gauge_provider_templates.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/plan/kartverket.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/gauge_provider.hpp"

namespace mov::providers {

using core::provider::Kartverket;

template class GaugeProvider<Kartverket>;
template Head<Result<io::Catalog<Kartverket>>>
    CatalogBuilder::fetch<Kartverket>(FetchOptions);
template QFuture<std::expected<Loaded<Kartverket>, fetch::Error>>
CatalogStore::load<Kartverket>() const;
template CatalogRefresh<Kartverket> CatalogStore::refresh<Kartverket>(
    std::shared_ptr<const io::Catalog<Kartverket>>);

}  // namespace mov::providers
