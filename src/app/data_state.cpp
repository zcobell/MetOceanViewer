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
  const view::SavedAnswerParts& kept = answer->parts();
  return {.raw = answer,
          .station = std::move(station),
          .asked = kept.range,
          .request = std::move(request),
          .requested = kept.at,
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
            auto choice = view::answered_choice(arrival.request.station);
            if (not choice) {
              return nullptr;
            }
            auto made = view::SavedAnswer::make({.range = arrival.asked,
                                                 .choice = *std::move(choice),
                                                 .at = arrival.requested,
                                                 .fetched = arrival.fetched,
                                                 .name = std::move(name),
                                                 .location = location,
                                                 .inputs = all_inputs(*raw)});
            return made ? std::make_shared<const view::SavedAnswer>(
                              *std::move(made))
                        : nullptr;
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
