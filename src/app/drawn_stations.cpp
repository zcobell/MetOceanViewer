// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/drawn_stations.hpp"

#include <algorithm>
#include <iterator>
#include <optional>
#include <ranges>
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
  std::vector<view::PickLayer> marks;
  for (const ProjectLayer& project : projects.layers()) {
    if (not project.shown) {
      continue;
    }
    std::visit(core::Overloaded{[&](const StationLayer& stations) {
                                  layers.emplace_back(view::ProjectPickLayer{
                                      .payload = stations.data()->payload,
                                      .rings = projects.rings(project.id)});
                                },
                                [&marks](const MarkLayer& layer) {
                                  marks.emplace_back(view::MarkPickLayer{
                                      .index = layer.data()->index,
                                      .payload = layer.payload()});
                                }},
               project.content);
  }
  // Later marks are drawn over earlier ones, and pick takes the first of a
  // rank.
  std::ranges::copy(marks | std::views::reverse, std::back_inserter(layers));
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
