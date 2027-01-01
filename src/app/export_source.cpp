// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/export_source.hpp"

#include <QObject>
#include <QString>
#include <algorithm>
#include <cstddef>
#include <expected>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_page.hpp"
#include "mov/app/compare_chart_feed.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/compare_words.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/member_runs.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/to_list.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/axis_key.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/export.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/viewport.hpp"

namespace mov::app {

namespace {

/// `ref` as its catalog has it, else as the session saved it, else by its id
/// alone.
template <io::CatalogProvider P>
[[nodiscard]] view::ExportStation catalog_station(
    const StationSources& stations, const view::CatalogRef<P>& ref) {
  const SharedLayer<P>& layer = stations.catalogs.layer<P>();
  const auto* const entry = layer ? layer->catalog->find(ref.id) : nullptr;
  if (entry != nullptr) {
    return view::ExportStation{entry->station};
  }
  const auto saved = stations.answers != nullptr
                         ? stations.answers->place_of(ref)
                         : std::nullopt;
  return saved ? view::ExportStation{core::GaugeStation<P>{
                     .id = ref.id,
                     .name = saved->name,
                     .location = saved->location,
                     .validity = {}}}
               : view::ExportStation{ref};
}

/// A layer's name as a file can have it: the user can type what no file takes.
[[nodiscard]] core::StationText layer_text(const QString& name) {
  return core::StationText::make(name.toStdString())
      .value_or(core::StationText{});
}

/// nullopt for a project station whose layer is gone.
[[nodiscard]] std::optional<view::ExportStation> export_station(
    StationSources stations, const view::StationRef& ref) {
  using Found = std::optional<view::ExportStation>;
  return std::visit(
      core::Overloaded{
          [&]<io::CatalogProvider P>(const view::CatalogRef<P>& r) -> Found {
            return catalog_station(stations, r);
          },
          [&](const view::ProjectStationRef& r) -> Found {
            const core::FileStation* const station =
                stations.projects.station(r);
            const ProjectLayer* const layer = stations.projects.find(r.layer);
            return station != nullptr and layer != nullptr
                       ? Found{view::ExportStation{r, *station,
                                                   layer_text(layer->name)}}
                       : std::nullopt;
          }},
      ref);
}

/// Why a station in a state without data has none, or not yet: Details' states
/// and a member's.
struct WhyNoData {
  using Why = std::variant<view::NotReady, view::NoSamples>;

  Why operator()(const Loading& /*state*/) const { return loading; }
  Why operator()(const Waiting& /*state*/) const { return loading; }
  Why operator()(const Fetching& /*state*/) const { return loading; }
  Why operator()(const Displaying& /*state*/) const { return loading; }
  Why operator()(const Failed& state) const {
    // It answered: no download failed.
    if (std::holds_alternative<fetch::NoData>(state.failure.error)) {
      return view::NoSamples{};
    }
    return failed;
  }
  Why operator()(const Stalled& /*state*/) const { return stalled; }
  Why operator()(const Cancelled& /*state*/) const { return cancelled; }
  Why operator()(const NotOffered& /*state*/) const { return not_offered; }
  Why operator()(const Unlisted& /*state*/) const { return unlisted; }
  Why operator()(const HeldBack& /*state*/) const { return held_back; }

 private:
  using enum view::NotReady;
};

/// What `run` gives a member under its measure, or why there is nothing yet.
[[nodiscard]] std::expected<std::variant<view::RunOfMember, view::SitsOut>,
                            view::NotReady>
given_by(const MemberRun& run, StationSources stations) {
  using Out = std::expected<std::variant<view::RunOfMember, view::SitsOut>,
                            view::NotReady>;
  return std::visit(
      core::Overloaded{[](Displaying) -> Out {
                         return std::unexpected{view::NotReady::loading};
                       },
                       [](fetch::Thrown) -> Out {
                         return std::unexpected{view::NotReady::failed};
                       },
                       [](const view::SitsOut& why) -> Out { return why; },
                       [&](const RunAtMember& at) -> Out {
                         auto station = export_station(stations, at.station);
                         if (not station) {
                           // Its layer has just gone, and the next measure is
                           // on its way.
                           return std::unexpected{view::NotReady::loading};
                         }
                         return view::RunOfMember{
                             .station = *std::move(station), .lines = at.lines};
                       }},
      run);
}

/// `station` as a member in `state`: its data under `measure`, or why it has
/// none. `run` is what it has of a run; null while it has nothing.
[[nodiscard]] std::variant<view::WaitingMember, view::ReadyMember> member_in(
    const MemberState& state, const view::ExportStation& station,
    const view::Measure& measure, const MemberRun* run,
    StationSources stations) {
  using Out = std::variant<view::WaitingMember, view::ReadyMember>;
  const auto waiting = [&station](const auto& why) -> Out {
    return view::WaitingMember{.station = station.named(), .why = why};
  };
  return std::visit(
      core::Overloaded{
          [&](const Ready& ready) -> Out {
            view::ReadyMember member{.station = station,
                                     .display = ready.shown->shared()};
            if (not view::run_of(measure)) {
              return member;
            }
            if (run == nullptr) {
              return waiting(view::NotReady::loading);
            }
            const auto given = given_by(*run, stations);
            if (not given) {
              return waiting(given.error());
            }
            std::visit([&member](const auto& one) { member.gives = one; },
                       *given);
            return member;
          },
          [&](const auto& none) -> Out { return waiting(WhyNoData{}(none)); }},
      state);
}

/// Details' station, or why there is nothing of it.
[[nodiscard]] std::expected<view::ExportSnapshot, NoSnapshot> selected_station(
    const Details& details, const Chart& chart, StationSources stations) {
  using Out = std::expected<view::ExportSnapshot, NoSnapshot>;
  // Details is Loading for a turn after its station went, too.
  if (details.stationId().isEmpty()) {
    return std::unexpected{NoSnapshot{NothingSelected{}}};
  }
  return std::visit(
      core::Overloaded{[&](const Ready& /*ready*/) -> Out {
                         return station_snapshot(chart, stations)
                             .transform([](view::DetailsSnapshot s) {
                               return view::ExportSnapshot{std::move(s)};
                             });
                       },
                       [](const Empty& /*empty*/) -> Out {
                         return std::unexpected{NoSnapshot{NothingSelected{}}};
                       },
                       [](const auto& none) -> Out {
                         return std::unexpected{std::visit(
                             [](auto why) { return NoSnapshot{why}; },
                             WhyNoData{}(none))};
                       }},
      details.state());
}

/// Calls `changed` when what a picture of `chart` shows does.
void follow_chart(const Chart& chart, QObject* receiver,
                  const std::function<void()>& changed) {
  QObject::connect(&chart, &Chart::contentChanged, receiver, changed);
  QObject::connect(&chart, &Chart::visibilityChanged, receiver, changed);
  QObject::connect(&chart, &Chart::viewportChanged, receiver, changed);
}

/// The legend names each station and where it is from, so the title only
/// counts them.
[[nodiscard]] PictureWords compare_picture_words(const CompareChartFeed& feed,
                                                 StationSources stations) {
  const Chart& chart = feed.chart();
  const auto shown = std::ranges::count(chart.visibility(), true);
  return {.title = shown == 1
                       ? QStringLiteral("Comparison of 1 station")
                       : QStringLiteral("Comparison of %1 stations").arg(shown),
          .line = compare_words::heading(
              chart.content(),
              view::shown_groups(chart.content().panes(PaneLayout::overlay),
                                 chart.visibility()),
              compare_words::named(feed.charted_measure(), stations)),
          .legend_notes = to_list(
              chart.content().series() |
              std::views::transform([stations](const ChartSeries& series) {
                return source_line(facts_of(stations, series.owner));
              }))};
}

}  // namespace

std::expected<view::DetailsSnapshot, NoSnapshot> station_snapshot(
    const Chart& chart, StationSources stations) {
  // Of the content, not of the selection, which may be ahead of it.
  const std::span<const ChartSeries> series = chart.content().series();
  if (series.empty()) {
    return std::unexpected{NoSnapshot{NothingSelected{}}};
  }
  // None when its layer has just gone, and the selection with it.
  if (not export_station(stations, series.front().owner)) {
    return std::unexpected{NoSnapshot{NothingSelected{}}};
  }
  return view::DetailsSnapshot{
      .series = core::filter_map(
          std::views::zip(series, chart.visibility()),
          [stations](const auto& charted) {
            const auto& [s, shown] = charted;
            return export_station(stations, s.owner)
                .transform([&](const view::ExportStation& station) {
                  return view::ChartedSeries{.station = station,
                                             .series = s.series,
                                             .shown = bool{shown}};
                });
          }),
      .window = chart.viewport().transform(&view::Viewport::window)};
}

view::CompareSnapshot compare_snapshot(const CompareSources& compare,
                                       StationSources stations) {
  view::CompareSnapshot snapshot{
      .measure = compare.feed.measure(),
      .members = {},
      .span = compare.data.covered(),
      .window =
          compare.feed.chart().viewport().transform(&view::Viewport::window)};
  const auto exported =
      [&](const Member& member) -> std::optional<view::CompareMember> {
    // Both are there: the fetches have a state for each member, and the set
    // drops the stations of a layer with it.
    const MemberState* const state = compare.data.state(member.id);
    const auto station =
        export_station(stations, view::station_of(member.choice));
    if (state == nullptr or not station) {
      return std::nullopt;
    }
    return view::CompareMember{
        .state = member_in(*state, *station, snapshot.measure,
                           compare.feed.run_at(member.id), stations),
        .shown = member.shown};
  };
  std::ranges::transform(compare.set.members(), snapshot.members.begin(),
                         [&exported](const std::optional<Member>& member) {
                           return member.and_then(exported);
                         });
  return snapshot;
}

ExportSource station_source(Details& details, StationSources stations) {
  const Chart& chart = *details.chart();
  return {.chart = chart,
          .snapshot =
              [&details, &chart, stations] {
                return selected_station(details, chart, stations);
              },
          .words =
              [&chart, stations] {
                return station_words(
                    facts_of(stations, chart.content().series().front().owner));
              },
          .on_change =
              [&details, &chart, stations](
                  QObject* receiver, const std::function<void()>& changed) {
                follow_chart(chart, receiver, changed);
                QObject::connect(&details, &Details::stateChanged, receiver,
                                 changed);
                QObject::connect(&details, &Details::headerChanged, receiver,
                                 changed);
                QObject::connect(&stations.catalogs, &StationLayers::installed,
                                 receiver, changed);
              }};
}

ExportSource compare_source(CompareSources compare, StationSources stations) {
  using Snapshot = std::expected<view::ExportSnapshot, NoSnapshot>;
  return {.chart = compare.feed.chart(),
          .snapshot = [compare, stations]() -> Snapshot {
            if (compare.feed.units_are_changing()) {
              return std::unexpected{NoSnapshot{UnitsChanging{}}};
            }
            return compare_snapshot(compare, stations);
          },
          .words = [&feed = compare.feed,
                    stations] { return compare_picture_words(feed, stations); },
          .on_change =
              [compare, stations](QObject* receiver,
                                  const std::function<void()>& changed) {
                const auto& [set, data, feed] = compare;
                follow_chart(feed.chart(), receiver, changed);
                // What the chart does not show: a member that joins, waits or
                // fails.
                QObject::connect(&set, &CompareSet::added, receiver, changed);
                QObject::connect(&set, &CompareSet::removed, receiver, changed);
                QObject::connect(&set, &CompareSet::shownChanged, receiver,
                                 changed);
                QObject::connect(&data, &CompareData::stateChanged, receiver,
                                 changed);
                QObject::connect(&feed, &CompareChartFeed::measureChanged,
                                 receiver, changed);
                QObject::connect(&feed, &CompareChartFeed::standingsChanged,
                                 receiver, changed);
                QObject::connect(&feed,
                                 &CompareChartFeed::unitsAreChangingChanged,
                                 receiver, changed);
                QObject::connect(&stations.catalogs, &StationLayers::installed,
                                 receiver, changed);
              }};
}

}  // namespace mov::app
