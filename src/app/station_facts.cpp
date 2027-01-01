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

#include "mov/app/plain_line.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/io/file_type.hpp"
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
[[nodiscard]] StationFacts catalog_facts(const StationSources& sources,
                                         const view::CatalogRef<P>& ref) {
  const QString id = to_qstring(ref.id.value());
  StationFacts facts{.name = id,
                     .id = id,
                     .source = CatalogSource{.provider = P::source},
                     .token = to_qstring(core::to_token(P::source)),
                     .label = to_qstring(view::network_label<P>),
                     .type = {},
                     .at = std::nullopt};
  const auto placed = [&facts](const QString& name, const core::Location& at) {
    if (not name.isEmpty()) {
      facts.name = name;
    }
    facts.at = at;
  };
  const SharedLayer<P>& layer = sources.catalogs.layer<P>();
  const auto* const entry = layer ? layer->catalog->find(ref.id) : nullptr;
  if (entry != nullptr) {
    placed(to_qstring(entry->station.name.view()), entry->station.location);
    facts.type = first_type_label<P>(core::station_types(entry->caps));
  } else if (const auto saved = sources.answers != nullptr
                                    ? sources.answers->place_of(ref)
                                    : std::nullopt) {
    // From a file that anybody can have written.
    placed(plain_line(saved->name.view()), saved->location);
  }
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
  facts.id = plain_line(station->id.view());
  facts.name =
      station->name.empty() ? facts.id : plain_line(station->name.view());
  facts.label = layer->name;
  facts.type = stations->data()
                   ->kind
                   .transform([](io::FileType kind) {
                     return to_qstring(view::file_kind(kind).label);
                   })
                   .value_or(QString{});
  facts.source = ProjectSource{.color = stations->set().color};
  facts.at = station->location;
  return facts;
}

}  // namespace

StationFacts facts_of(StationSources sources, const view::StationRef& ref) {
  return std::visit(
      core::Overloaded{
          [&sources]<io::CatalogProvider P>(const view::CatalogRef<P>& r) {
            return catalog_facts(sources, r);
          },
          [&sources](const view::ProjectStationRef& r) {
            return project_facts(sources.projects, r);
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
