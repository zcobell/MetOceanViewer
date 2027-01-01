// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compare_chart_feed.hpp"

#include <QObject>
#include <QString>
#include <QTimeZone>
#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/display_task.hpp"
#include "mov/app/member_runs.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/chart_span.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_settings.hpp"

namespace mov::app {
namespace {

/// The name of `station`'s line under `measure`.
[[nodiscard]] QString label_of(const QString& station,
                               const view::ShownSeries& series,
                               const view::Measure& measure) {
  return view::is_stand_in(measure, series)
             ? QStringLiteral("%1 (predicted)").arg(station)
             : station;
}

/// The time all of `lines` cover.
[[nodiscard]] std::optional<core::TimeRange> hull_of(
    const std::vector<ChartSeries>& lines) {
  return view::chart_span(
      std::nullopt,
      lines | std::views::transform([](const ChartSeries& line) -> const auto& {
        return *line.series;
      }));
}

/// Whether both draw the same series under the same name. Who is shown is not
/// compared: the chart's flags follow the set's by themselves.
[[nodiscard]] bool same_line(const ChartSeries& a, const ChartSeries& b) {
  return a.series == b.series and a.owner == b.owner and a.color == b.color and
         a.label == b.label and a.line == b.line;
}

}  // namespace

ContentPolicy compare_policy(const std::optional<LastCompareChart>& last,
                             const ComparedTime& of,
                             std::span<const ChartSeries> series) {
  if (not last or
      (last->of.asked != of.asked and last->of.instants != of.instants)) {
    return Reset{};
  }
  ChartState state = last->state;
  state.visible = core::to_vector(
      series | std::views::transform(&ChartSeries::starts_visible));
  return Restore{.state = std::move(state)};
}

CompareChartFeed::CompareChartFeed(CompareChartSources sources,
                                   const Clock& clock, TimerSource& timers,
                                   QObject* parent)
    : QObject{parent},
      sources_{sources},
      told_measures_{measures()},
      runs_{{.set = sources.set,
             .data = sources.data,
             .pairs = sources.pairs,
             .projects = sources.stations.projects}},
      chart_{clock, timers} {
  // A member that joins has no line yet, but the first that is fetched makes
  // the span the set's range.
  QObject::connect(&sources_.set, &CompareSet::added, this,
                   &CompareChartFeed::follow);
  QObject::connect(&sources_.set, &CompareSet::removed, this,
                   &CompareChartFeed::follow);
  QObject::connect(&sources_.set, &CompareSet::shownChanged, this,
                   &CompareChartFeed::show_in_chart);
  QObject::connect(&sources_.set, &CompareSet::highlightedChanged, this,
                   &CompareChartFeed::highlight_in_chart);
  QObject::connect(&sources_.data, &CompareData::stateChanged, this,
                   &CompareChartFeed::follow);
  QObject::connect(&sources_.data, &CompareData::rangeChanged, this,
                   &CompareChartFeed::follow);
  QObject::connect(&sources_.display, &DisplaySetting::changed, this,
                   &CompareChartFeed::follow);
  QObject::connect(&sources_.stations.catalogs, &StationLayers::installed, this,
                   &CompareChartFeed::follow);
  QObject::connect(&sources_.stations.projects,
                   &ProjectLayerListModel::lineStyleChanged, this,
                   &CompareChartFeed::follow);
  QObject::connect(&sources_.pairs, &RunPairs::changed, this,
                   &CompareChartFeed::follow_runs);
  QObject::connect(&runs_, &MemberRuns::landed, this, [this] {
    follow();
    Q_EMIT standingsChanged();
  });
  QObject::connect(&chart_, &Chart::visibilityChanged, this,
                   &CompareChartFeed::show_in_set);
  follow();
  highlight_in_chart();
}

CompareChartFeed::~CompareChartFeed() = default;

std::vector<view::Measure> CompareChartFeed::measures() const {
  return view::measures(core::filter_map(
      sources_.pairs.inputs().layers, [](const view::PairingLayer& layer) {
        return layer.role == view::LayerRole::model ? std::optional{layer.id}
                                                    : std::nullopt;
      }));
}

const view::Measure& CompareChartFeed::charted_measure() const noexcept {
  return chart_.content().series().empty() ? measure_ : drawn_;
}

void CompareChartFeed::set_measure(view::Measure measure) {
  const view::Measure next = std::ranges::contains(measures(), measure)
                                 ? measure
                                 : view::Measure{view::SeriesMeasure::observed};
  if (std::exchange(measure_, next) == next) {
    return;
  }
  runs_.show(view::run_of(next));
  sources_.set.lead_by(view::run_of(next));
  follow();
  Q_EMIT measureChanged();
}

void CompareChartFeed::follow_runs() {
  const std::vector<view::Measure> now = measures();
  if (std::exchange(told_measures_, now) != now) {
    // The run of the measure can be among those that went.
    set_measure(measure_);
    Q_EMIT measuresChanged();
  }
  follow();
}

std::optional<MemberStanding> CompareChartFeed::standing_of(MemberId id) const {
  const auto* const own = std::get_if<view::SeriesMeasure>(&measure_);
  const MemberRun* const run = own == nullptr ? runs_.of(id) : nullptr;
  if (run == nullptr) {
    // Of a member without data it is why, whatever the measure.
    return sources_.data.standing_of(
        id, own != nullptr ? *own : view::SeriesMeasure::observed);
  }
  return standing(*run, measure_, sources_.data.covered());
}

// ---- The content ----

ComparedTime CompareChartFeed::time_now() const {
  const CompareRange* const range = sources_.data.range();
  if (range == nullptr or not sources_.set.any_fetched()) {
    return {};
  }
  const auto* const settled = std::get_if<SettledRange>(range);
  return {
      .asked = settled != nullptr ? std::optional{settled->asked} : of_.asked,
      .instants = sources_.data.covered()};
}

void CompareChartFeed::note_landings() {
  const std::optional<core::QueryRange> fetched = time_now().asked;
  landed_ = core::filter_map(
      sources_.set.members(),
      [&](const std::optional<Member>& member) -> std::optional<Landed> {
        const MemberState* const state =
            member ? sources_.data.state(member->id) : nullptr;
        if (state == nullptr or can_retry(*state)) {
          return std::nullopt;
        }
        const auto last = std::ranges::find(landed_, member->id, &Landed::id);
        const std::optional<Landed> before =
            last != landed_.end() ? std::optional{*last} : std::nullopt;
        if (not std::holds_alternative<Ready>(*state)) {
          return before;
        }
        const auto asked =
            view::is_fetched(member->choice) ? fetched : std::nullopt;
        return before and before->asked == asked
                   ? before
                   : std::optional{Landed{.id = member->id,
                                          .asked = asked,
                                          .debut = chart_.new_debut()}};
      });
}

void CompareChartFeed::follow() {
  const bool other_runs = runs_.follow();
  note_landings();
  update_lines();
  if (sources_.data.range() == nullptr) {
    last_.reset();
  }
  if (const bool changing = units_are_changing();
      std::exchange(told_changing_, changing) != changing) {
    Q_EMIT unitsAreChangingChanged();
  }
  if (other_runs) {
    Q_EMIT standingsChanged();
  }
}

void CompareChartFeed::update_lines() {
  const bool keeps = keeps_lines();
  std::vector<ChartSeries> next = lines();
  const ComparedTime of = time_now();
  const QTimeZone zone = sources_.display.time_zone();
  if (std::ranges::equal(next, chart_.content().series(), same_line) and
      (next.empty() or (of == of_ and zone == zone_))) {
    drawn_ = keeps ? drawn_ : measure_;
    return;
  }
  if (auto left = chart_.state()) {
    last_ = {.of = of_, .state = *std::move(left)};
  }
  // Freed on the pool: the last owner of a member's series is often the chart
  // (CompareData lets go of what it replaces when it has told of it).
  ChartContent before = chart_.content();
  if (next.empty()) {
    chart_.set_content({}, Reset{});
  } else {
    const ContentPolicy policy = compare_policy(last_, of, next);
    const auto span = of.instants ? of.instants : hull_of(next);
    of_ = of;
    zone_ = zone;
    drawn_ = keeps ? drawn_ : measure_;
    chart_.set_content(content_in_zone(std::move(next), zone, span), policy);
  }
  drop_on_pool(std::move(before));
}

std::vector<ChartSeries> CompareChartFeed::lines() const {
  if (not keeps_lines()) {
    return drawn_lines();
  }
  return drawn_ == measure_ or not units_are_changing()
             ? held_lines()
             : std::vector<ChartSeries>{};
}

bool CompareChartFeed::keeps_lines() const {
  return units_are_changing() or
         (drawn_ != measure_ and runs_.first_on_their_way());
}

std::vector<ChartSeries> CompareChartFeed::drawn_lines() const {
  return core::filter_map(
      std::views::zip(view::CompareSlot::all, sources_.set.members()),
      [this](const auto& place) {
        const auto& [slot, member] = place;
        return member ? line_of(slot, *member) : std::nullopt;
      });
}

std::vector<ChartSeries> CompareChartFeed::held_lines() const {
  const auto held = [this](const ChartSeries& line) {
    const Member* const member = member_of(line);
    const MemberState* const state =
        member != nullptr ? sources_.data.state(member->id) : nullptr;
    if (state == nullptr or not std::holds_alternative<Ready>(*state)) {
      return std::optional<ChartSeries>{};
    }
    // Hidden, shown or drawn in another style since the line was made.
    std::optional same{line};
    same->starts_visible = member->shown;
    same->line = sources_.stations.projects.line_style(line.owner);
    return same;
  };
  return core::filter_map(chart_.content().series(), held);
}

std::optional<ChartSeries> CompareChartFeed::line_of(
    view::CompareSlot slot, const Member& member) const {
  const std::optional<MemberStanding> shown = standing_of(member.id);
  const auto* const drawn = shown ? std::get_if<Drawn>(&*shown) : nullptr;
  if (drawn == nullptr) {
    return std::nullopt;
  }
  const view::StationRef station = view::station_of(member.choice);
  // A run's series are the run's, wherever they are named.
  const MemberRun* const run =
      std::holds_alternative<view::ModelMeasure>(measure_) ? runs_.of(member.id)
                                                           : nullptr;
  const auto* const at =
      run != nullptr ? std::get_if<RunAtMember>(run) : nullptr;
  const view::StationRef owner = at != nullptr ? at->station : station;
  const auto landed = std::ranges::find(landed_, member.id, &Landed::id);
  return ChartSeries{
      .series = drawn->series,
      .owner = owner,
      .color = slot,
      .label = label_of(facts_of(sources_.stations, station).name,
                        *drawn->series, measure_),
      .starts_visible = member.shown,
      .debut =
          landed != landed_.end() ? std::optional{landed->debut} : std::nullopt,
      .line = sources_.stations.projects.line_style(owner)};
}

bool CompareChartFeed::units_are_changing() const {
  return runs_.units_are_changing() or
         std::ranges::any_of(
             sources_.set.members(),
             [this](const std::optional<Member>& member) {
               const MemberState* const state =
                   member ? sources_.data.state(member->id) : nullptr;
               const auto* const ready =
                   state != nullptr ? std::get_if<Ready>(state) : nullptr;
               return ready != nullptr and
                      ready->inputs.choice.units != sources_.display.units();
             });
}

// ---- Who is shown ----

const Member* CompareChartFeed::member_of(const ChartSeries& line) const {
  const std::optional<view::CompareSlot> slot = line.color.slot();
  if (not slot) {
    return nullptr;
  }
  const std::optional<Member>& member = sources_.set.members()[slot->index()];
  return member ? &*member : nullptr;
}

void CompareChartFeed::show_in_chart() {
  std::vector<bool> flags = core::to_vector(
      std::views::zip(chart_.content().series(), chart_.visibility()) |
      std::views::transform([this](const auto& shown) -> bool {
        const auto& [line, visible] = shown;
        const Member* const member = member_of(line);
        return member != nullptr ? member->shown : visible;
      }));
  const bool before = std::exchange(chart_follows_, true);
  chart_.set_visibility(std::move(flags));
  chart_follows_ = before;
}

void CompareChartFeed::show_in_set() {
  if (chart_follows_) {
    return;
  }
  // All of them first: whoever hears of one may give the chart other lines.
  const auto changed = core::filter_map(
      std::views::zip(chart_.content().series(), chart_.visibility()),
      [this](const auto& shown) {
        const auto& [line, visible] = shown;
        const Member* const member = member_of(line);
        return member != nullptr and member->shown != visible
                   ? std::optional{std::pair<MemberId, bool>{member->id,
                                                             visible}}
                   : std::nullopt;
      });
  for (const auto& [id, is_shown] : changed) {
    sources_.set.set_shown(id, is_shown);
  }
}

void CompareChartFeed::highlight_in_chart() {
  const std::optional<MemberId> id = sources_.set.highlighted();
  chart_.set_highlighted(id ? sources_.set.slot_of(*id) : std::nullopt);
}

}  // namespace mov::app
