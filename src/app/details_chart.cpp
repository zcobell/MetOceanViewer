// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/details_chart.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <variant>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/data_state.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/viewport.hpp"

namespace mov::app {
namespace {

[[nodiscard]] ChartParameter parameter_of(const view::StationChoice& choice,
                                          const view::DisplayedSeries& shown) {
  return std::visit(
      core::Overloaded{
          [](const view::CoopsChoice& coops) -> ChartParameter {
            return coops.product().choice;
          },
          [](const view::UsgsChoice& usgs) -> ChartParameter {
            const auto* const menu =
                std::get_if<view::UsgsSeriesMenu>(&usgs.series);
            const auto chosen =
                menu != nullptr ? menu->chosen_series() : std::nullopt;
            return chosen ? ChartParameter{*chosen} : ChartParameter{};
          },
          [&shown](const view::NdbcChoice&) -> ChartParameter {
            return shown.series.empty()
                       ? ChartParameter{}
                       : ChartParameter{
                             shown.series.front().series().meta().quantity()};
          },
          [](const view::NoStation&) { return ChartParameter{}; },
          [](const view::ProjectStation&) { return ChartParameter{}; },
          [&choice](const view::CoopsUnlisted&) -> ChartParameter {
            // A saved answer that came before the catalog.
            const auto wished = view::coops_product(choice);
            return wished ? ChartParameter{*wished} : ChartParameter{};
          }},
      choice);
}

}  // namespace

ChartSubject chart_subject(const Arrival& arrival,
                           const view::DisplayedSeries& shown) {
  return std::visit(
      core::Overloaded{[&shown](const FetchedArrival& fetched) {
                         const view::RequestState& request = fetched.request;
                         return ChartSubject{
                             .station = fetched.station,
                             .parameter = parameter_of(request.station, shown),
                             .range = request.range};
                       },
                       [](const ProjectArrival& project) {
                         return ChartSubject{.station = project.station,
                                             .parameter = {},
                                             .range = std::nullopt};
                       }},
      arrival);
}

ContentPolicy content_policy(const std::optional<LastChart>& last,
                             const ChartSubject& next,
                             std::span<const ChartSeries> series) {
  if (not last or last->subject.station != next.station) {
    return Reset{};
  }
  const bool same_range = last->subject.range == next.range;
  const bool same_parameter = last->subject.parameter == next.parameter;
  if (not same_range and not same_parameter) {
    return Reset{};
  }
  // Another parameter's series are none of the last one's, whatever their
  // names: each starts as it does on a new chart.
  const std::span<const ChartSeries> before =
      same_parameter ? last->content.series() : std::span<const ChartSeries>{};
  const ChartState& left = last->state;
  return Restore{
      .state = {.viewport = same_range ? left.viewport : left.viewport.reset(),
                .visible = kept_visibility(series, before, left.visible),
                .keyed = same_range ? left.keyed : std::nullopt}};
}

}  // namespace mov::app
