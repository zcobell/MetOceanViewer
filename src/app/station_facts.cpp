// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/station_facts.hpp"

#include <QString>
#include <QStringList>
#include <algorithm>
#include <optional>
#include <span>
#include <string_view>
#include <variant>

#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/network_table.hpp"

namespace mov::app {

namespace {

/// The label of the first of `types` in P's order; empty for none.
template <io::CatalogProvider P>
[[nodiscard]] QString first_type_label(core::TypeSet types) {
  const std::span<const core::StationType> order = core::station_types_of<P>();
  const auto first = std::ranges::find_if(
      order, [types](core::StationType t) { return types.contains(t); });
  return first == order.end() ? QString{} : to_qstring(view::label(*first));
}

template <io::CatalogProvider P>
[[nodiscard]] StationFacts catalog_facts(const StationLayers& catalogs,
                                         const view::CatalogRef<P>& ref) {
  const QString id = to_qstring(ref.id.value());
  StationFacts facts{.name = id,
                     .id = id,
                     .source = CatalogSource{.provider = P::source},
                     .token = to_qstring(core::to_token(P::source)),
                     .label = to_qstring(view::network_label<P>),
                     .type = {},
                     .at = std::nullopt};
  const SharedLayer<P>& layer = catalogs.layer<P>();
  const auto* const entry = layer ? layer->catalog->find(ref.id) : nullptr;
  if (entry == nullptr) {
    return facts;
  }
  if (const std::string_view name = entry->station.name.view();
      not name.empty()) {
    facts.name = to_qstring(name);
  }
  facts.type = first_type_label<P>(core::station_types(entry->caps));
  facts.at = entry->station.location;
  return facts;
}

[[nodiscard]] StationFacts project_facts(const ProjectLayerListModel& projects,
                                         const view::ProjectStationRef& ref) {
  StationFacts facts{.name = {},
                     .id = {},
                     .source = ProjectSource{.color = {}},
                     .token = to_qstring(project_source_token),
                     .label = {},
                     .type = {},
                     .at = std::nullopt};
  const ProjectLayer* const layer = projects.find(ref.layer);
  const core::FileStation* const station = projects.station(ref);
  const StationLayer* const stations =
      layer != nullptr ? stations_of(*layer) : nullptr;
  if (stations == nullptr or station == nullptr) {
    return facts;
  }
  facts.id = to_qstring(station->id.view());
  facts.name =
      station->name.empty() ? facts.id : to_qstring(station->name.view());
  facts.label = layer->name;
  facts.type = to_qstring(view::file_kind(stations->data()->kind).label);
  facts.source = ProjectSource{.color = stations->set().color};
  facts.at = station->location;
  return facts;
}

}  // namespace

StationFacts facts_of(const StationLayers& catalogs,
                      const ProjectLayerListModel& projects,
                      const view::StationRef& ref) {
  return std::visit(
      core::Overloaded{
          [&catalogs]<io::CatalogProvider P>(const view::CatalogRef<P>& r) {
            return catalog_facts(catalogs, r);
          },
          [&projects](const view::ProjectStationRef& r) {
            return project_facts(projects, r);
          }},
      ref);
}

QString types_text(StationSources sources, const view::StationRef& ref) {
  return std::visit(
      core::Overloaded{
          [&sources]<io::CatalogProvider P>(const view::CatalogRef<P>& r) {
            const SharedLayer<P>& layer = sources.catalogs.layer<P>();
            const auto* const entry =
                layer ? layer->catalog->find(r.id) : nullptr;
            const core::TypeSet types = entry != nullptr
                                            ? core::station_types(entry->caps)
                                            : core::TypeSet{};
            QStringList labels;
            for (const core::StationType type : core::station_types_of<P>()) {
              if (types.contains(type)) {
                labels.append(to_qstring(view::label(type)));
              }
            }
            return labels.join(QStringLiteral(", "));
          },
          [](const view::ProjectStationRef&) { return QString{}; }},
      ref);
}

}  // namespace mov::app
