// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/data_state.hpp"

#include <memory>
#include <optional>
#include <utility>
#include <variant>

#include "mov/app/displayed.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/usgs_series_menu.hpp"

namespace mov::app {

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

FetchedArrival saved_arrival(std::shared_ptr<const view::SavedAnswer> answer,
                             view::StationRef station,
                             view::RequestState request) {
  const core::TimeRange at = answer->at;
  const core::Time fetched = answer->fetched;
  return {.raw = std::move(answer),
          .station = std::move(station),
          .request = std::move(request),
          .requested = at,
          .fetched = fetched};
}

std::shared_ptr<const view::SavedAnswer> saved_in(
    const FetchedArrival& arrival) {
  const auto* const saved =
      std::get_if<std::shared_ptr<const view::SavedAnswer>>(&arrival.raw);
  return saved != nullptr ? *saved : nullptr;
}

std::shared_ptr<const view::SavedAnswer> saved_answer(
    view::Question asked, const FetchedArrival& arrival, core::StationText name,
    core::Location location) {
  const auto* const kept =
      std::get_if<std::shared_ptr<const view::SavedAnswer>>(&arrival.raw);
  if (kept != nullptr and (*kept)->asked == asked) {
    return *kept;
  }
  const auto* const usgs =
      std::get_if<view::UsgsChoice>(&arrival.request.station);
  return std::make_shared<const view::SavedAnswer>(view::SavedAnswer{
      .asked = std::move(asked),
      .at = arrival.requested,
      .fetched = arrival.fetched,
      .name = std::move(name),
      .location = location,
      .site = usgs != nullptr ? usgs->series.transform(
                                    [](const view::UsgsSeriesMenu& menu) {
                                      return menu.site();
                                    })
                              : std::nullopt,
      .inputs = std::visit(
          core::Overloaded{
              [](const std::shared_ptr<const RawSeries>& raw) {
                return all_inputs(*raw);
              },
              [](const std::shared_ptr<const view::SavedAnswer>& saved) {
                return saved->inputs;
              }},
          arrival.raw)});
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
