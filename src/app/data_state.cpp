// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/data_state.hpp"

#include <optional>
#include <utility>
#include <variant>

#include "mov/app/displayed.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/core/time.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

std::optional<ProjectSeries> series_of(const ProjectLayerListModel& layers,
                                       const view::ProjectStationRef& station) {
  const ProjectLayer* const layer = layers.find(station.layer);
  const StationLayer* const stations =
      layer != nullptr ? stations_of(*layer) : nullptr;
  if (stations == nullptr) {
    return std::nullopt;
  }
  return ProjectSeries{.layer = stations->data(),
                       .station = station.station,
                       .settings = stations->set().series};
}

Arrival up_to_date(Arrival arrival, const ProjectLayerListModel& layers) {
  if (auto* const project = std::get_if<ProjectArrival>(&arrival)) {
    if (auto now = series_of(layers, project->station)) {
      project->raw = *std::move(now);
    }
  }
  return arrival;
}

bool is_of(const Arrival& arrival, view::LayerId layer) {
  const auto* const project = std::get_if<ProjectArrival>(&arrival);
  return project != nullptr and project->station.layer == layer;
}

SeriesSource source_of(const Arrival& arrival) {
  return std::visit([](const auto& a) { return SeriesSource{a.raw}; }, arrival);
}

view::StationRef station_of(const Arrival& arrival) {
  return std::visit([](const auto& a) { return view::StationRef{a.station}; },
                    arrival);
}

std::optional<core::TimeRange> requested_of(const Arrival& arrival) {
  const auto* const fetched = std::get_if<FetchedArrival>(&arrival);
  return fetched != nullptr ? std::optional{fetched->requested} : std::nullopt;
}

}  // namespace mov::app
