// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/data_state.hpp"

#include <memory>
#include <optional>
#include <utility>
#include <variant>

#include "mov/app/displayed.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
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
                       .settings = stations->set().series,
                       .role = stations->set().role};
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
  return std::visit(
      core::Overloaded{
          [](const FetchedArrival& a) {
            return std::visit([](const auto& raw) { return SeriesSource{raw}; },
                              a.raw);
          },
          [](const ProjectArrival& a) { return SeriesSource{a.raw}; }},
      arrival);
}

Derivation derivation_of(const FetchedArrival& arrival,
                         core::UnitSystem units) {
  const auto* const buoy =
      std::get_if<view::NdbcChoice>(&arrival.request.station);
  return {.source = source_of(arrival),
          .inputs = {.units = units,
                     .column = buoy != nullptr ? buoy->column : std::nullopt}};
}

std::optional<Derivation> derivation_of(const ProjectLayerListModel& layers,
                                        const view::ProjectStationRef& station,
                                        core::UnitSystem units) {
  return series_of(layers, station).transform([units](ProjectSeries series) {
    return Derivation{.source = std::move(series),
                      .inputs = {.units = units, .column = std::nullopt}};
  });
}

FetchedArrival saved_arrival(std::shared_ptr<const view::SavedAnswer> answer,
                             view::StationRef station,
                             view::RequestState request) {
  const view::SavedAnswerParts& kept = answer->parts();
  return {.raw = answer,
          .station = std::move(station),
          .asked = kept.range.range(),
          .request = std::move(request),
          .requested = kept.range.at(),
          .fetched = kept.fetched};
}

std::shared_ptr<const view::SavedAnswer> saved_in(
    const FetchedArrival& arrival) {
  const auto* const saved =
      std::get_if<std::shared_ptr<const view::SavedAnswer>>(&arrival.raw);
  return saved != nullptr ? *saved : nullptr;
}

std::shared_ptr<const view::SavedAnswer> saved_answer(
    const FetchedArrival& arrival, core::StationText name,
    core::Location location) {
  using Shared = std::shared_ptr<const view::SavedAnswer>;
  return std::visit(
      core::Overloaded{
          [](const Shared& saved) { return saved; },
          [&](const std::shared_ptr<const RawSeries>& raw) -> Shared {
            const auto range =
                core::ResolvedRange::make(arrival.asked, arrival.requested);
            auto choice = view::answered_choice(arrival.request.station);
            if (not range or not choice) {
              return nullptr;
            }
            return std::make_shared<const view::SavedAnswer>(
                view::SavedAnswerParts{.range = *range,
                                       .choice = *std::move(choice),
                                       .fetched = arrival.fetched,
                                       .name = std::move(name),
                                       .location = location,
                                       .inputs = all_inputs(*raw)});
          }},
      arrival.raw);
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
