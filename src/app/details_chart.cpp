// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/details_chart.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/model_comparison.hpp"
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

std::optional<std::size_t> compared_series(const Arrival& arrival,
                                           const Displayed& shown) {
  const auto* const project = std::get_if<ProjectArrival>(&arrival);
  if (project == nullptr or not is_of_run(*project)) {
    return std::nullopt;
  }
  const std::vector<view::ShownSeries>& series = shown.series().series;
  return comparison_subject(arrival, shown)
      .and_then([&series](const ComparisonSubject& subject) {
        const auto found = std::ranges::find(
            series, subject.quantity, [](const view::ShownSeries& s) {
              return s.series().meta().quantity();
            });
        return found != series.end() ? std::optional{static_cast<std::size_t>(
                                           found - series.begin())}
                                     : std::nullopt;
      });
}

ChartContent composed(ChartParts parts) {
  const std::span<const ChartSeries> own = parts.own.series();
  std::vector<ChartSeries> series{own.begin(), own.end()};
  std::optional<ChartColor> free;
  if (parts.run) {
    ChartSeries& compared = series[parts.run->series];
    free = compared.color;
    // Alone, it is named by what it is of: whose it is, the heading says.
    if (parts.lines.empty()) {
      parts.run->look.name = compared.label;
    }
    compared = in_look(std::move(compared), parts.run->look);
  }
  // Those that come with the station's own data are drawn in with them.
  const bool own_was_there =
      not parts.before.empty() and parts.before.front().debut == parts.debut;
  const auto debut_of = [&](const ChartSeries& line) {
    const auto was = std::ranges::find_if(
        parts.before,
        [&line](const ChartSeries& b) { return same_series(b, line); });
    return was != parts.before.end() ? was->debut : std::optional{parts.late};
  };
  std::ranges::transform(
      parts.lines, std::back_inserter(series), [&](ChartSeries& line) {
        line.debut = own_was_there ? debut_of(line) : parts.debut;
        if (free and line.series->role() == view::SeriesRole::other) {
          line.color = *free;
        }
        return std::move(line);
      });
  // It covers the span that `own` covers.
  return ChartContent::make({.series = std::move(series),
                             .zone = parts.own.zone(),
                             .span = parts.own.span()})
      .value();
}

}  // namespace mov::app
