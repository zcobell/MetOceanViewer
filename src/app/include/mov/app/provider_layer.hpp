// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QFuture>
#include <QString>
#include <expected>
#include <memory>

#include "mov/fetch/thrown.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/search.hpp"
#include "mov/view/station_payload.hpp"

namespace mov::app {

/// One provider's station layer as the app holds it (docs/gui-design.md
/// §5.2): the catalog in use, the payload built from it, its GeoJSON
/// as the QString the map's SourceParameter takes, and its search index. Built
/// on a worker (build_layer) and shared read-only, as shared_ptr<const
/// ProviderLayer>: what StationLayers installs, and whose catalog the next
/// refresh starts from.
template <io::CatalogProvider P>
struct ProviderLayer {
  using Provider = P;

  std::shared_ptr<const io::Catalog<P>> catalog;
  /// view::build_station_payload(*catalog)'s payload, kept for the
  /// counts and the pointer.
  view::StationPayload payload;
  /// Its GeoJSON in UTF-16, converted on the worker so the GUI thread only
  /// hands it over (the map transcodes it back to UTF-8 when it parses the
  /// source, §5.2). The UTF-8 text is not kept.
  QString geojson;
  /// The catalog's stations as search compares them (search_index_of,
  /// §4.8).
  view::SearchIndex search;
  /// The gauges by where they are, to pair with runs' stations.
  view::SharedGauges<P> gauges;
};

template <io::CatalogProvider P>
using SharedLayer = std::shared_ptr<const ProviderLayer<P>>;

/// A layer, or what the build threw (it ran out of memory, or a bug).
template <io::CatalogProvider P>
using LayerBuild = std::expected<SharedLayer<P>, fetch::Thrown>;

/// The layer of `catalog`, which must not be null. CPU work (measured for
/// the USGS catalog in §4.5): run it on a worker, never on the GUI thread
/// (§3.4 rule 1).
template <io::CatalogProvider P>
[[nodiscard]] LayerBuild<P> build_layer(
    std::shared_ptr<const io::Catalog<P>> catalog) noexcept;

/// build_layer on the global pool. The future always finishes with a value;
/// consume it with then(context, f) and take_finished(). A pool task: never
/// cancel it or a chain on it (§3.4 rule 2); a superseded build is dropped
/// by its consumer.
template <io::CatalogProvider P>
[[nodiscard]] QFuture<LayerBuild<P>> build_layer_on_pool(
    std::shared_ptr<const io::Catalog<P>> catalog);

}  // namespace mov::app
