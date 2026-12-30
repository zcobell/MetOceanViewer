// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/drawn_stations.hpp"

#include <optional>
#include <variant>
#include <vector>

#include "mov/app/map_camera.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/view/camera_view.hpp"
#include "mov/view/pick.hpp"
#include "mov/view/station_layer.hpp"
#include "mov/view/station_payload.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

std::vector<view::PickLayer> drawn_layers(StationSources sources) {
  const StationLayers& catalogs = sources.catalogs;
  const ProjectLayerListModel& projects = sources.projects;
  // Loops: two kinds of layer go into one list.
  std::vector<view::PickLayer> layers;
  layers.reserve(view::catalog_layer_table.size() + projects.layers().size());
  for (const view::CatalogLayerInfo& row : view::catalog_layer_table) {
    if (const view::StationPayload* payload =
            catalogs.payload(view::layer_network(row.layer))) {
      layers.emplace_back(view::CatalogPickLayer{
          .payload = *payload, .shown = catalogs.shown(), .layer = row.layer});
    }
  }
  for (const ProjectLayer& project : projects.layers()) {
    if (not project.shown) {
      continue;
    }
    std::visit(core::Overloaded{[&](const StationLayer& stations) {
                                  layers.emplace_back(view::ProjectPickLayer{
                                      .payload = stations.data()->payload,
                                      .rings = projects.rings(project.id)});
                                },
                                [&layers](const MarkLayer& marks) {
                                  layers.emplace_back(view::MarkPickLayer{
                                      .index = marks.data()->index,
                                      .payload = marks.payload()});
                                }},
               project.content);
  }
  return layers;
}

std::vector<view::StationHere> stations_here(const MapCamera& camera,
                                             StationSources sources,
                                             const view::StationRef& station) {
  const std::optional<view::CameraView>& view = camera.current();
  const std::optional<core::Location> at = facts_of(sources, station).at;
  if (not view or not at) {
    return {};
  }
  return view::stations_here(drawn_layers(sources), station,
                             core::to_mercator(*at), view->scale);
}

}  // namespace mov::app
