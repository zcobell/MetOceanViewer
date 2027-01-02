// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/also_here.hpp"

#include <QObject>
#include <QString>
#include <QVariant>
#include <QtCore/Qt>
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <variant>
#include <vector>

#include "mov/app/compare_set.hpp"
#include "mov/app/layer_color.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_choices.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/type_list.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/same_place.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

/// Where `station`'s source stands in the list: a project's before the
/// catalogs, these as the map stacks them.
[[nodiscard]] std::ptrdiff_t source_rank(const view::StationRef& station) {
  return std::visit(
      core::Overloaded{
          []<io::CatalogProvider P>(const view::CatalogRef<P>&) {
            return 1 + std::distance(view::catalog_layer_table.begin(),
                                     std::ranges::find(
                                         view::catalog_layer_table, P::source,
                                         &view::CatalogLayerInfo::source));
          },
          [](const view::ProjectStationRef&) { return std::ptrdiff_t{0}; }},
      station);
}

struct Named {
  view::StationRef ref;
  QString name;
};

/// The stations at `station`'s place, without it.
[[nodiscard]] std::vector<Named> others_at(StationSources sources,
                                           const view::StationRef& station) {
  const StationFacts facts = facts_of(sources, station);
  if (not facts.at) {
    return {};
  }
  const std::string name = facts.name.toStdString();
  const view::PlacedStation here{.ref = station, .name = name, .at = *facts.at};
  std::vector<Named> found;
  core::for_each_type(core::AppNetworks{}, [&]<class P>() {
    if (const SharedLayer<P>& layer = sources.catalogs.layer<P>()) {
      auto near =
          layer->catalog->entries() |
          std::views::filter([&here](const io::CatalogEntry<P>& e) {
            const view::PlacedStation other{
                .ref = view::CatalogRef<P>{.id = e.station.id},
                .name = e.station.name.view(),
                .at = e.station.location};
            return other.ref != here.ref and view::at_one_place(here, other);
          });
      std::ranges::transform(
          near, std::back_inserter(found),
          [&sources](const io::CatalogEntry<P>& e) {
            const view::StationRef ref =
                view::CatalogRef<P>{.id = e.station.id};
            return Named{.ref = ref, .name = facts_of(sources, ref).name};
          });
    }
  });
  const auto add_stations = [&](const StationLayer& stations) {
    for (const view::ProjectStationRef& ref : stations.data()->payload.refs()) {
      const StationFacts other = facts_of(sources, ref);
      if (other.at and view::StationRef{ref} != station and
          view::at_one_place(here, {.ref = ref, .name = {}, .at = *other.at})) {
        found.push_back(Named{.ref = ref, .name = other.name});
      }
    }
  };
  for (const ProjectLayer& layer : sources.projects.layers()) {
    std::visit(core::Overloaded{add_stations,
                                [](const HwmLayer&) {
                                  // The row compares and opens stations.
                                }},
               layer.content);
  }
  std::ranges::stable_sort(found, [](const Named& a, const Named& b) {
    const std::ptrdiff_t rank_a = source_rank(a.ref);
    const std::ptrdiff_t rank_b = source_rank(b.ref);
    return rank_a != rank_b ? rank_a < rank_b
                            : a.name.compare(b.name, Qt::CaseInsensitive) < 0;
  });
  return found;
}

}  // namespace

AlsoHere::AlsoHere(StationSources sources, Selection& selection,
                   CompareSet& compared, QObject* parent)
    : QObject{parent},
      sources_{sources},
      selection_{selection},
      set_{compared},
      rows_{sources, selection, compared} {
  QObject::connect(&selection_, &Selection::changed, this, &AlsoHere::update);
  QObject::connect(&sources_.catalogs, &StationLayers::installed, this,
                   &AlsoHere::update);
  QObject::connect(&sources_.projects, &ProjectLayerListModel::layersChanged,
                   this, &AlsoHere::update);
  QObject::connect(&rows_, &StationChoices::rowsChanged, this,
                   &AlsoHere::changed);
}

AlsoHere::~AlsoHere() = default;

void AlsoHere::update() {
  const std::optional<view::StationRef> selected = selection_.station();
  const std::vector<Named> others =
      selected ? others_at(sources_, *selected) : std::vector<Named>{};
  rows_.show(
      core::to_vector(others | std::views::transform([](const Named& other) {
                        return view::Selected{other.ref};
                      })));
}

void AlsoHere::choose(int row) {
  if (const auto station = rows_.station_at(row)) {
    selection_.select(*station);
  }
}

void AlsoHere::toggleCompared(int row) {
  if (const auto station = rows_.station_at(row)) {
    set_.toggle(*station);
  }
}

QVariant AlsoHere::first(StationChoices::Role role) const {
  return rows_.data(rows_.index(0), role);
}

QString AlsoHere::firstSource() const {
  return first(StationChoices::SourceRole).toString();
}

LayerColor AlsoHere::firstColor() const {
  return first(StationChoices::LayerColorRole).value<LayerColor>();
}

QString AlsoHere::firstDetail() const {
  return first(StationChoices::DetailRole).toString();
}

}  // namespace mov::app
