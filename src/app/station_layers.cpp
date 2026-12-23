// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/station_layers.hpp"

#include <QObject>
#include <QString>
#include <QStringList>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

#include "mov/app/network_tree_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/search_fold.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/country.hpp"
#include "mov/view/in_view.hpp"
#include "mov/view/network_rows.hpp"
#include "mov/view/network_tree.hpp"
#include "mov/view/type_visibility.hpp"

namespace mov::app {

namespace {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

/// A name folded as station search folds it.
[[nodiscard]] std::string fold(std::string_view name) {
  return fold_for_search(
      QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())));
}

/// The catalog's network tree, the home country first.
[[nodiscard]] view::NetworkTree catalog_tree(
    std::optional<view::CountryCode> home) {
  return view::NetworkTree{view::catalog_networks(), home, fold};
}

/// The counts by the tree's numbers: each type number's station type in its
/// provider's counts, each network's drawn stations.
[[nodiscard]] TreeCounts tree_counts(const NetworkCounts& counts) {
  TreeCounts out;
  for (const core::StationType t : view::catalog_tree_types) {
    const auto network = view::network_index(core::source_of(t));
    out.by_type.push_back(
        network ? counts.at(*network).transform(
                      [t](const view::InViewCounts& c) { return c.of(t); })
                : std::nullopt);
  }
  for (const std::optional<view::InViewCounts>& c : counts) {
    out.by_network.push_back(
        c.transform([](const view::InViewCounts& n) { return n.drawn; }));
  }
  return out;
}

}  // namespace

LayerSource::LayerSource(core::DataSource source, QObject* parent)
    : QObject{parent}, source_{source} {}

LayerSource::~LayerSource() = default;

QString LayerSource::sourceToken() const {
  const std::string_view token = core::to_token(source_);
  return QString::fromUtf8(token.data(), static_cast<qsizetype>(token.size()));
}

void LayerSource::set_geojson(QString geojson) {
  geojson_ = std::move(geojson);
  Q_EMIT geoJsonChanged();
}

StationLayers::StationLayers(QObject* parent)
    : StationLayers{std::nullopt, parent} {}

StationLayers::StationLayers(std::optional<view::CountryCode> home,
                             QObject* parent)
    : QObject{parent},
      sources_{make_sources(
          this, std::make_index_sequence<view::network_table.size()>{})},
      shown_{view::catalog_type_set(catalog_tree(home).start_shown(
          view::catalog_shown(view::default_shown_types)))},
      rows_{catalog_tree(home), view::catalog_shown(shown_), fold,
            [this](const view::ShownTypes& shown) {
              set_shown(view::catalog_type_set(shown));
            }} {}

StationLayers::~StationLayers() = default;

template <io::CatalogProvider P>
void StationLayers::install(SharedLayer<P> layer) {
  std::get<SharedLayer<P>>(layers_) = std::move(layer);
  recount_one<P>();
  update_rows();
  Q_EMIT countsChanged();
  Q_EMIT installed(P::source);
  const SharedLayer<P>& now = std::get<SharedLayer<P>>(layers_);
  sources_[view::network_of<P>].set_geojson(now ? now->geojson : QString{});
}

template void StationLayers::install(SharedLayer<Coops>);
template void StationLayers::install(SharedLayer<Usgs>);
template void StationLayers::install(SharedLayer<Ndbc>);

const view::StationPayload* StationLayers::payload(
    core::DataSource source) const noexcept {
  const view::StationPayload* found = nullptr;
  const auto match = [&found, source](const auto& layer) {
    using Layer = typename std::remove_cvref_t<decltype(layer)>::element_type;
    if (layer and Layer::Provider::source == source) {
      found = &layer->payload;
    }
  };
  std::apply([&match](const auto&... layer) { (match(layer), ...); }, layers_);
  return found;
}

void StationLayers::set_count_box(const core::MercatorBox& box) {
  box_ = box;
  recount();
}

void StationLayers::set_shown(core::TypeSet shown) {
  if (shown == shown_) {
    return;
  }
  shown_ = shown;
  recount();
  Q_EMIT shownChanged();
}

template <io::CatalogProvider P>
void StationLayers::recount_one() {
  const SharedLayer<P>& l = layer<P>();
  counts_[view::network_of<P>] =
      l and box_ ? std::optional{view::count_in_view(l->payload, *box_, shown_)}
                 : std::nullopt;
}

void StationLayers::recount() {
  view::for_each_catalog_provider([this]<class P>() { recount_one<P>(); });
  update_rows();
  Q_EMIT countsChanged();
}

void StationLayers::update_rows() {
  rows_.update(view::catalog_shown(shown_), tree_counts(counts_));
}

std::optional<std::uint32_t> StationLayers::drawn_in_view() const noexcept {
  std::optional<std::uint32_t> sum;
  for (const std::optional<view::InViewCounts>& counts : counts_) {
    if (counts) {
      sum = sum.value_or(0) + counts->drawn;
    }
  }
  return sum;
}

LayerSource* StationLayers::source(int network) {
  if (network < 0 or std::cmp_greater_equal(network, sources_.size())) {
    return nullptr;
  }
  return &sources_[static_cast<std::size_t>(network)];
}

QStringList StationLayers::shownTypes() const {
  QStringList tokens;
  for (const core::StationType t : core::every_station_type) {
    if (shown_.contains(t)) {
      const std::string_view token = core::to_token(t);
      tokens.push_back(QString::fromUtf8(token.data(),
                                         static_cast<qsizetype>(token.size())));
    }
  }
  return tokens;
}

}  // namespace mov::app
