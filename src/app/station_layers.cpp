// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/station_layers.hpp"

#include <QObject>
#include <QString>
#include <QStringList>
#include <cstddef>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

#include "mov/app/network_tree_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/search_fold.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/country.hpp"
#include "mov/view/in_view.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/network_tree.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/type_states.hpp"
#include "mov/view/type_visibility.hpp"

namespace mov::app {

namespace {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

/// A name folded as station search folds it.
[[nodiscard]] std::string fold(std::string_view name) {
  return fold_for_search(to_qstring(name));
}

/// The catalog's network tree, the home region first.
[[nodiscard]] view::NetworkTree catalog_tree(
    std::optional<view::CountryCode> home) {
  return view::NetworkTree{view::catalog_networks(), home, fold};
}

/// What a provider's payload draws in the view, once it is counted.
[[nodiscard]] std::optional<std::uint32_t> drawn_of(
    const std::optional<view::InViewCounts>& counts) noexcept {
  return counts.transform([](const view::InViewCounts& c) { return c.drawn; });
}

/// The counts by the tree's numbers: each type number's station type in its
/// provider's counts, each network's drawn stations.
[[nodiscard]] TreeCounts tree_counts(const NetworkCounts& counts) {
  const auto of_type = [&counts](core::StationType t) {
    return view::network_index(core::source_of(t))
        .and_then([&](view::Network network) {
          return counts[network].transform(
              [t](const view::InViewCounts& c) { return c.of(t); });
        });
  };
  return {
      .by_type = core::to_vector(view::catalog_tree_types |
                                 std::views::transform(of_type)),
      .by_network = core::to_vector(counts | std::views::transform(drawn_of))};
}

}  // namespace

LayerSource::LayerSource(QObject* parent) : QObject{parent} {}

LayerSource::~LayerSource() = default;

void LayerSource::set_geojson(QString geojson) {
  geojson_ = std::move(geojson);
  Q_EMIT geoJsonChanged();
}

StationLayers::StationLayers(QObject* parent)
    : StationLayers{std::nullopt, parent} {}

StationLayers::StationLayers(std::optional<view::CountryCode> home,
                             QObject* parent)
    : StationLayers{catalog_tree(home), parent} {}

StationLayers::StationLayers(view::NetworkTree tree, QObject* parent)
    : QObject{parent},
      sources_{[this](view::Network /*network*/) { return LayerSource{this}; }},
      shown_{view::catalog_type_set(
          tree.start_shown(view::catalog_shown(view::default_shown_types)))},
      network_tree_{std::move(tree), view::catalog_shown(shown_),
                    view::catalog_shown(view::default_shown_types),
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
  unavailable_[view::network_of<P>] = false;
  Q_EMIT gaugesChanged();
  Q_EMIT installed(P::source);
  const SharedLayer<P>& now = std::get<SharedLayer<P>>(layers_);
  sources_[view::network_of<P>].set_geojson(now ? now->geojson : QString{});
}

template void StationLayers::install(SharedLayer<Coops>);
template void StationLayers::install(SharedLayer<Usgs>);
template void StationLayers::install(SharedLayer<Ndbc>);

template <io::CatalogProvider P>
void StationLayers::set_unavailable() {
  if (layer<P>() == nullptr and
      not std::exchange(unavailable_[view::network_of<P>], true)) {
    Q_EMIT gaugesChanged();
  }
}

template void StationLayers::set_unavailable<Coops>();
template void StationLayers::set_unavailable<Usgs>();
template void StationLayers::set_unavailable<Ndbc>();

view::Gauges StationLayers::gauges() const {
  view::Gauges gauges;
  view::for_each_catalog_provider([&]<class P>() {
    auto& network = std::get<view::NetworkGauges<P>>(gauges);
    if (const SharedLayer<P>& installed = this->template layer<P>()) {
      network = installed->gauges;
    } else if (unavailable_[view::network_of<P>]) {
      network = view::Unavailable{};
    }
  });
  return gauges;
}

const view::StationPayload* StationLayers::payload(
    view::Network network) const noexcept {
  const view::StationPayload* found = nullptr;
  std::ignore = core::any_of_types(core::AppNetworks{}, [&]<class P>() {
    const SharedLayer<P>& l = this->template layer<P>();
    if (view::network_of<P> != network) {
      return false;
    }
    found = l ? &l->payload : nullptr;
    return true;
  });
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

void StationLayers::show_saved(const view::TypeStates& saved) {
  set_shown(view::catalog_type_set(network_tree_.tree().saved_shown(
      saved, view::catalog_shown(view::default_shown_types))));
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
  network_tree_.update(view::catalog_shown(shown_), tree_counts(counts_));
}

std::optional<std::uint32_t> StationLayers::drawn_in_view() const noexcept {
  return view::sum_of_known(counts_ | std::views::transform(drawn_of));
}

LayerSource* StationLayers::source(const QString& token) {
  const std::optional<core::DataSource> source =
      core::parse_data_source(token.toStdString());
  const std::optional<view::Network> network =
      source.and_then(view::network_index);
  return network.transform([this](view::Network n) { return &sources_[n]; })
      .value_or(nullptr);
}

QStringList StationLayers::shownTypes() const {
  return to_list(core::app_station_types |
                 std::views::filter([this](core::StationType t) {
                   return shown_.contains(t);
                 }) |
                 std::views::transform([](core::StationType t) {
                   return to_qstring(core::to_token(t));
                 }));
}

}  // namespace mov::app
