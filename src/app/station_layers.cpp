// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/station_layers.hpp"

#include <QObject>
#include <QString>
#include <QStringList>
#include <concepts>
#include <cstddef>
#include <optional>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

#include "mov/app/provider_layer.hpp"
#include "mov/app/station_type_list_model.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/in_view.hpp"
#include "mov/view/network_rows.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/type_visibility.hpp"

namespace mov::app {

namespace {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

template <io::CatalogProvider P>
[[nodiscard]] QString geojson_of(const SharedLayer<P>& layer) {
  return layer ? layer->geojson : QString{};
}

}  // namespace

StationLayers::StationLayers(QObject* parent)
    : QObject{parent},
      shown_{view::default_shown_types},
      rows_{view::default_shown_types,
            [this](core::TypeSet shown) { set_shown(shown); }} {}

StationLayers::~StationLayers() = default;

template <io::CatalogProvider P>
void StationLayers::install(SharedLayer<P> layer) {
  std::get<SharedLayer<P>>(layers_) = std::move(layer);
  recount();
  if constexpr (std::same_as<P, Coops>) {
    Q_EMIT coopsInstalled();
  } else if constexpr (std::same_as<P, Usgs>) {
    Q_EMIT usgsInstalled();
  } else {
    Q_EMIT ndbcInstalled();
  }
}

template void StationLayers::install(SharedLayer<Coops>);
template void StationLayers::install(SharedLayer<Usgs>);
template void StationLayers::install(SharedLayer<Ndbc>);

bool StationLayers::in_catalog(const view::StationRef& ref) const {
  return std::visit(
      core::Overloaded{
          [this]<io::CatalogProvider P>(const view::CatalogRef<P>& r) {
            const SharedLayer<P>& l = layer<P>();
            return l and l->catalog->find(r.id) != nullptr;
          },
          [](const view::ProjectStationRef&) { return false; }},
      ref);
}

void StationLayers::set_view(const core::MercatorBox& box) {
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

std::optional<view::InViewCounts> StationLayers::counts(
    core::DataSource source) const {
  const std::size_t i = network_index(source);
  return i < counts_.size() ? counts_[i] : std::nullopt;
}

void StationLayers::recount() {
  std::apply(
      [this](const auto&... layer) {
        const auto count = [this](const auto& l) {
          using P = typename std::remove_cvref_t<decltype(*l)>::Provider;
          std::optional<view::InViewCounts>& slot =
              counts_[network_index(P::source)];
          slot = l and box_ ? std::optional{view::count_in_view(l->payload,
                                                                *box_, shown_)}
                            : std::nullopt;
        };
        (count(layer), ...);
      },
      layers_);
  rows_.update(shown_, counts_);
}

QString StationLayers::coopsGeoJson() const {
  return geojson_of(layer<Coops>());
}
QString StationLayers::usgsGeoJson() const { return geojson_of(layer<Usgs>()); }
QString StationLayers::ndbcGeoJson() const { return geojson_of(layer<Ndbc>()); }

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
