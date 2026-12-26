// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/export_source.hpp"

#include <QString>
#include <QStringList>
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
#include "mov/app/chart_words.hpp"
#include "mov/app/compare_chart_feed.hpp"
#include "mov/app/compare_fetch.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/details.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/image_page.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/error.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/axis_key.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/export.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/viewport.hpp"

namespace mov::app {

namespace {

/// `ref` as its catalog has it, else by its id alone.
template <io::CatalogProvider P>
[[nodiscard]] view::ExportStation catalog_station(
    const StationLayers& catalogs, const view::CatalogRef<P>& ref) {
  const SharedLayer<P>& layer = catalogs.layer<P>();
  const auto* const entry = layer ? layer->catalog->find(ref.id) : nullptr;
  return entry != nullptr ? view::ExportStation{entry->station}
                          : view::ExportStation{ref};
}

/// nullopt for a project station whose layer is gone.
[[nodiscard]] std::optional<view::ExportStation> export_station(
    StationSources stations, const view::StationRef& ref) {
  using Found = std::optional<view::ExportStation>;
  return std::visit(
      core::Overloaded{
          [&]<io::CatalogProvider P>(const view::CatalogRef<P>& r) -> Found {
            return catalog_station(stations.catalogs, r);
          },
          [&](const view::ProjectStationRef& r) -> Found {
            const core::FileStation* const station =
                stations.projects.station(r);
            return station != nullptr ? Found{view::ExportStation{r, *station}}
                                      : std::nullopt;
          }},
      ref);
}

/// `station` as a member in `state`: its data, or why it has none.
[[nodiscard]] std::variant<view::WaitingMember, view::ReadyMember> member_in(
    const MemberState& state, const view::ExportStation& station) {
  using Out = std::variant<view::WaitingMember, view::ReadyMember>;
  using enum view::NotReady;
  const auto waiting = [&station](auto why) -> Out {
    return view::WaitingMember{.station = station.named(), .why = why};
  };
  return std::visit(
      core::Overloaded{
          [&](const Ready& ready) -> Out {
            return view::ReadyMember{.station = station,
                                     .display = ready.shown->shared()};
          },
          [&](const Waiting&) { return waiting(loading); },
          [&](const Fetching&) { return waiting(loading); },
          [&](const Displaying&) { return waiting(loading); },
          [&](const Failed& e) {
            return std::holds_alternative<fetch::NoData>(e.failure.error)
                       ? waiting(view::NoSamples{})
                       : waiting(failed);
          },
          [&](const Stalled&) { return waiting(stalled); },
          [&](const Cancelled&) { return waiting(cancelled); },
          [&](const NotOffered&) { return waiting(not_offered); },
          [&](const Unlisted&) { return waiting(unlisted); }},
      state);
}

[[nodiscard]] QString measure_word(view::Measure measure) {
  switch (measure) {
    case view::Measure::observed:
      return QStringLiteral("Observed");
    case view::Measure::predicted:
      return QStringLiteral("Predicted");
    case view::Measure::residual:
      break;
  }
  return QStringLiteral("Residual · Observed minus predicted");
}

/// "Water level · Observed": the quantities shown, each once, and the measure.
/// A stacked pane's title is its station's, so nothing else in the image may
/// name them. A residual's word names what it is.
[[nodiscard]] QString measure_line(const CompareChartFeed& feed) {
  QString measure = measure_word(feed.measure());
  if (feed.measure() == view::Measure::residual) {
    return measure;
  }
  const ChartContent& content = feed.chart().content();
  QStringList quantities;
  std::ranges::transform(view::shown_groups(content.panes(PaneLayout::overlay),
                                            feed.chart().visibility()),
                         std::back_inserter(quantities),
                         [&content](const view::AxisGroup& pane) {
                           return chart_words::pane_title(content, pane);
                         });
  quantities.removeDuplicates();
  return quantities.isEmpty()
             ? measure
             : QStringLiteral("%1 · %2").arg(
                   quantities.join(QStringLiteral(", ")), measure);
}

/// The legend names each station and where it is from, so the title only
/// counts them.
[[nodiscard]] PictureWords comparison_words(const CompareChartFeed& feed,
                                            StationSources stations) {
  const Chart& chart = feed.chart();
  const auto shown = std::ranges::count(chart.visibility(), true);
  QStringList notes;
  std::ranges::transform(chart.content().series(), std::back_inserter(notes),
                         [stations](const ChartSeries& series) {
                           return source_line(facts_of(stations, series.owner));
                         });
  return {.title = shown == 1
                       ? QStringLiteral("Comparison of 1 station")
                       : QStringLiteral("Comparison of %1 stations").arg(shown),
          .line = measure_line(feed),
          .legend_notes = std::move(notes)};
}

}  // namespace

std::optional<view::StationSnapshot> station_snapshot(const Chart& chart,
                                                      StationSources stations) {
  // One chart, one station: every series of Details' has the same owner. Asked
  // of the content, not of the selection, which may be ahead of it.
  const std::span<const ChartSeries> series = chart.content().series();
  if (series.empty()) {
    return std::nullopt;
  }
  std::optional<view::ExportStation> station =
      export_station(stations, series.front().owner);
  if (not station) {
    return std::nullopt;
  }
  auto charted = core::to_vector(
      std::views::zip(series, chart.visibility()) |
      std::views::transform([](const auto& charted_one) {
        const auto& [s, shown] = charted_one;
        return view::ChartedSeries{.series = s.series, .shown = bool{shown}};
      }));
  return view::StationSnapshot{
      .station = *std::move(station),
      .series = std::move(charted),
      .window = chart.viewport().transform(&view::Viewport::window)};
}

view::CompareSnapshot compare_snapshot(const ComparisonSources& comparison,
                                       StationSources stations) {
  view::CompareSnapshot snapshot{
      .measure = comparison.feed.measure(),
      .members = {},
      .span = comparison.fetch.covered(),
      .window = comparison.feed.chart().viewport().transform(
          &view::Viewport::window)};
  const auto exported =
      [&](const Member& member) -> std::optional<view::CompareMember> {
    // Both are there: the fetches have a state for each member, and the set
    // drops the stations of a layer with it.
    const MemberState* const state = comparison.fetch.state(member.id);
    const auto station =
        export_station(stations, view::station_of(member.choice));
    if (state == nullptr or not station) {
      return std::nullopt;
    }
    return view::CompareMember{.state = member_in(*state, *station),
                               .shown = member.shown};
  };
  std::ranges::transform(comparison.set.members(), snapshot.members.begin(),
                         [&exported](const std::optional<Member>& member) {
                           return member.and_then(exported);
                         });
  return snapshot;
}

ExportSource station_source(const Chart& chart, StationSources stations) {
  return {
      .chart = chart,
      .snapshot = [&chart, stations]() -> std::optional<view::ExportSnapshot> {
        return station_snapshot(chart, stations);
      },
      .words =
          [&chart, stations] {
            return station_words(
                facts_of(stations, chart.content().series().front().owner));
          }};
}

ExportSource comparison_source(ComparisonSources comparison,
                               StationSources stations) {
  return {.chart = comparison.feed.chart(),
          .snapshot = [comparison,
                       stations]() -> std::optional<view::ExportSnapshot> {
            return compare_snapshot(comparison, stations);
          },
          .words = [&feed = comparison.feed,
                    stations] { return comparison_words(feed, stations); }};
}

}  // namespace mov::app
