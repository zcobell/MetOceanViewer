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
            const auto chosen =
                usgs.series ? usgs.series->chosen_series() : std::nullopt;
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
          [](const view::CoopsUnlisted&) { return ChartParameter{}; }},
      choice);
}

/// Whether two displays of one station have the same series here (Chart's
/// rule for Keep, the station aside).
[[nodiscard]] bool same_series(const ChartSeries& a, const ChartSeries& b) {
  return a.label == b.label and a.series->role() == b.series->role() and
         a.series->series().meta().quantity() ==
             b.series->series().meta().quantity();
}

/// Each of `series` as visible as it was on `last`, a new one as it starts.
[[nodiscard]] std::vector<bool> visibility_after(
    const LastChart& last, std::span<const ChartSeries> series) {
  const std::span<const ChartSeries> before = last.content.series();
  return core::to_vector(
      series | std::views::transform([&](const ChartSeries& s) -> bool {
        const auto was = std::ranges::find_if(
            before, [&s](const ChartSeries& b) { return same_series(b, s); });
        return was != before.end()
                   ? bool{last.state.visible.at(
                         static_cast<std::size_t>(was - before.begin()))}
                   : s.starts_visible;
      }));
}

}  // namespace

ChartSubject chart_subject(const view::StationRef& station,
                           const view::RequestState& request,
                           const view::DisplayedSeries& shown) {
  const bool from_memory =
      std::holds_alternative<view::ProjectStationRef>(station);
  return {.station = station,
          .parameter = parameter_of(request.station, shown),
          .range = from_memory ? std::nullopt : std::optional{request.range}};
}

ContentPolicy content_policy(const std::optional<LastChart>& last,
                             const ChartSubject& next,
                             std::span<const ChartSeries> series) {
  if (not last or last->subject.station != next.station or
      last->subject.parameter != next.parameter) {
    return Reset{};
  }
  const view::Viewport& window = last->state.viewport;
  return Restore{.state = {.viewport = last->subject.range == next.range
                                           ? window
                                           : window.reset(),
                           .visible = visibility_after(*last, series)}};
}

}  // namespace mov::app
