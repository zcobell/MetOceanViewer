// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compare_chart_feed.hpp"

#include <QObject>
#include <QString>
#include <QTimeZone>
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
#include "mov/app/clock.hpp"
#include "mov/app/compare_fetch.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/display_task.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/zone_offsets.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/chart_span.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/zone_offsets.hpp"

namespace mov::app {
namespace {

/// `station`'s line under `measure`. The measure "observed" may draw a
/// prediction (view::member_series), which must not pass for an observation.
[[nodiscard]] QString label_of(const QString& station,
                               const view::ShownSeries& series,
                               view::Measure measure) {
  const bool stands_in = measure == view::Measure::observed and
                         series.role() == view::SeriesRole::predicted;
  return stands_in ? QStringLiteral("%1 (predicted)").arg(station) : station;
}

/// Whether both draw the same series under the same name. Who is shown is not
/// compared: the chart's flags follow the set's by themselves.
[[nodiscard]] bool same_line(const ChartSeries& a, const ChartSeries& b) {
  return a.series == b.series and a.owner == b.owner and a.color == b.color and
         a.label == b.label;
}

[[nodiscard]] bool covers(const view::ZoneOffsets& table,
                          core::TimeRange span) {
  return table.covers().begin() <= span.begin() and
         span.end() <= table.covers().end();
}

}  // namespace

CompareChartFeed::CompareChartFeed(CompareChartSources sources,
                                   const Clock& clock, TimerSource& timers,
                                   QObject* parent)
    : QObject{parent}, sources_{sources}, chart_{clock, timers} {
  // A member that joins has no line yet: stateChanged tells of the first.
  QObject::connect(&sources_.set, &CompareSet::removed, this,
                   &CompareChartFeed::follow);
  QObject::connect(&sources_.set, &CompareSet::shownChanged, this,
                   &CompareChartFeed::show_in_chart);
  QObject::connect(&sources_.fetch, &CompareFetch::stateChanged, this,
                   &CompareChartFeed::follow);
  QObject::connect(&sources_.fetch, &CompareFetch::rangeChanged, this,
                   &CompareChartFeed::on_range_changed);
  QObject::connect(&sources_.display, &DisplaySetting::changed, this,
                   &CompareChartFeed::follow);
  QObject::connect(&sources_.stations.catalogs, &StationLayers::installed, this,
                   &CompareChartFeed::follow);
  QObject::connect(&chart_, &Chart::visibilityChanged, this,
                   &CompareChartFeed::show_in_set);
  on_range_changed();
}

CompareChartFeed::~CompareChartFeed() = default;

void CompareChartFeed::set_measure(view::Measure measure) {
  if (std::exchange(measure_, measure) == measure) {
    return;
  }
  follow();
  Q_EMIT measureChanged();
}

// ---- The content ----

void CompareChartFeed::follow() {
  const CompareRange* const range = sources_.fetch.range();
  const std::optional<core::TimeRange> requested =
      range != nullptr ? instants_of(*range) : std::nullopt;
  std::vector<ChartSeries> next = lines();
  const std::span<const ChartSeries> shown = chart_.content().series();
  if (next.empty() and range == nullptr) {
    left_.reset();  // the set is empty: the next one is another chart
  }
  if (std::ranges::equal(next, shown, same_line) and
      (next.empty() or (requested_ == requested and table_ and
                        table_->zone == sources_.display.time_zone()))) {
    return;
  }

  ContentPolicy policy = Keep{};
  if (next.empty()) {
    if (range != nullptr) {
      left_ = chart_.state();
    }
  } else if (auto left = std::exchange(left_, std::nullopt)) {
    left->visible = core::to_vector(
        next | std::views::transform(&ChartSeries::starts_visible));
    policy = Restore{.state = *std::move(left)};
  }
  // Freed on the pool: the last owner of a member's series is often the chart
  // (CompareFetch lets go of what it replaces when it has told of it).
  ChartContent before = chart_.content();
  ChartContent content =
      next.empty() ? ChartContent{} : content_of(std::move(next), requested);
  requested_ = requested;
  chart_.set_content(std::move(content), policy);
  drop_on_pool(std::move(before));
}

void CompareChartFeed::on_range_changed() {
  // First, so that what the lines of the range before leave behind is theirs.
  follow();
  const CompareRange* const range = sources_.fetch.range();
  const auto* const settled =
      range != nullptr ? std::get_if<SettledRange>(range) : nullptr;
  if (settled != nullptr and asked_ != settled->asked) {
    asked_ = settled->asked;
    left_.reset();
  }
}

std::vector<ChartSeries> CompareChartFeed::lines() const {
  const bool changing = units_are_changing();
  std::vector<ChartSeries> out;
  for (std::size_t i = 0; i < view::CompareSlot::count; ++i) {
    const auto slot = view::CompareSlot::make(i);
    const std::optional<Member>& member = sources_.set.members()[i];
    if (not slot or not member) {
      continue;
    }
    const MemberState* const state = sources_.fetch.state(member->id);
    if (state == nullptr or not std::holds_alternative<Ready>(*state)) {
      continue;
    }
    if (changing) {
      if (const ChartSeries* const line = line_of(*member)) {
        out.push_back(*line);
      }
      continue;
    }
    const MemberRow shown = row(*state, measure_);
    if (const auto* const drawn = std::get_if<Drawn>(&shown)) {
      const view::StationRef station = view::station_of(member->choice);
      out.push_back(
          {.series = drawn->series,
           .owner = station,
           .color = *slot,
           .label = label_of(facts_of(sources_.stations, station).name,
                             *drawn->series, measure_),
           .starts_visible = member->shown});
    }
  }
  return out;
}

bool CompareChartFeed::units_are_changing() const {
  return std::ranges::any_of(
      sources_.set.members(), [this](const std::optional<Member>& member) {
        const MemberState* const state =
            member ? sources_.fetch.state(member->id) : nullptr;
        const auto* const ready =
            state != nullptr ? std::get_if<Ready>(state) : nullptr;
        return ready != nullptr and
               ready->inputs.choice.units != sources_.display.units();
      });
}

const ChartSeries* CompareChartFeed::line_of(const Member& member) const {
  const std::span<const ChartSeries> shown = chart_.content().series();
  const auto line = std::ranges::find(shown, view::station_of(member.choice),
                                      &ChartSeries::owner);
  return line != shown.end() ? &*line : nullptr;
}

ChartContent CompareChartFeed::content_of(
    std::vector<ChartSeries> lines,
    const std::optional<core::TimeRange>& requested) {
  const auto span = view::chart_span(
      requested,
      lines | std::views::transform(
                  [](const ChartSeries& s) -> const view::ShownSeries& {
                    return *s.series;
                  }));
  const QTimeZone zone = sources_.display.time_zone();
  if (span and
      not(table_ and table_->zone == zone and covers(table_->offsets, *span))) {
    table_ = {.zone = zone, .offsets = zone_offsets(zone, *span)};
  }
  // The table covers the span, so there is no refusal.
  return ChartContent::make(
             {.series = std::move(lines),
              .zone = table_ ? table_->offsets : view::ZoneOffsets::utc(),
              .requested = requested})
      .value_or(ChartContent{});
}

// ---- Who is shown ----

void CompareChartFeed::show_in_chart(MemberId id) {
  const Member* const member = sources_.set.find(id);
  const ChartSeries* const line =
      member != nullptr ? line_of(*member) : nullptr;
  if (line != nullptr) {
    const std::span<const ChartSeries> shown = chart_.content().series();
    chart_.setVisible(static_cast<int>(line - shown.data()), member->shown);
  }
}

void CompareChartFeed::show_in_set() {
  // All of them first: whoever hears of one may give the chart other lines.
  std::vector<std::pair<MemberId, bool>> changed;
  const std::span<const ChartSeries> shown = chart_.content().series();
  for (std::size_t i = 0; i < shown.size(); ++i) {
    const auto slot = sources_.set.slot_of(shown[i].owner);
    const std::optional<Member> member =
        slot ? sources_.set.members()[slot->index()] : std::nullopt;
    if (member and member->shown != chart_.visibility()[i]) {
      changed.emplace_back(member->id, chart_.visibility()[i]);
    }
  }
  for (const auto& [id, is_shown] : changed) {
    sources_.set.set_shown(id, is_shown);
  }
}

}  // namespace mov::app
