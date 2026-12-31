// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/provider_layer.hpp"

#include <QFuture>
#include <QString>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>
#include <expected>
#include <memory>
#include <string>
#include <utility>

#include "mov/app/search_fold.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/search.hpp"
#include "mov/view/station_payload.hpp"

namespace mov::app {

template <io::CatalogProvider P>
LayerBuild<P> build_layer(
    std::shared_ptr<const io::Catalog<P>> catalog) noexcept {
  auto task = [&catalog]() -> LayerBuild<P> {
    view::BuiltPayload built = view::build_station_payload(*catalog);
    const QString geojson = QString::fromStdString(built.geojson);
    built.geojson = std::string{};  // freed before the layer is made
    view::SearchIndex search = search_index_of(*catalog);
    view::SharedGauges<P> gauges{catalog};
    return std::make_shared<const ProviderLayer<P>>(
        ProviderLayer<P>{.catalog = std::move(catalog),
                         .payload = std::move(built.payload),
                         .geojson = geojson,
                         .search = std::move(search),
                         .gauges = std::move(gauges)});
  };
  auto on_throw = [](fetch::Thrown thrown) noexcept -> LayerBuild<P> {
    return std::unexpected{thrown};
  };
  return fetch::guarded(task, on_throw);
}

template <io::CatalogProvider P>
QFuture<LayerBuild<P>> build_layer_on_pool(
    std::shared_ptr<const io::Catalog<P>> catalog) {
  // build_layer lets no exception out.
  return QtConcurrent::run(QThreadPool::globalInstance(),
                           [catalog = std::move(catalog)]() mutable noexcept {
                             return build_layer<P>(std::move(catalog));
                           });
}

template LayerBuild<core::provider::Coops> build_layer(
    std::shared_ptr<const io::CoopsCatalog>) noexcept;
template LayerBuild<core::provider::Usgs> build_layer(
    std::shared_ptr<const io::UsgsCatalog>) noexcept;
template LayerBuild<core::provider::Ndbc> build_layer(
    std::shared_ptr<const io::NdbcCatalog>) noexcept;
template QFuture<LayerBuild<core::provider::Coops>> build_layer_on_pool(
    std::shared_ptr<const io::CoopsCatalog>);
template QFuture<LayerBuild<core::provider::Usgs>> build_layer_on_pool(
    std::shared_ptr<const io::UsgsCatalog>);
template QFuture<LayerBuild<core::provider::Ndbc>> build_layer_on_pool(
    std::shared_ptr<const io::NdbcCatalog>);

}  // namespace mov::app
