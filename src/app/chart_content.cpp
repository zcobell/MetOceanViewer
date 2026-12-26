// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_content.hpp"

#include <QChar>
#include <QString>
#include <QTimeZone>
#include <algorithm>
#include <cassert>
#include <expected>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/zone_offsets.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/axis_key.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/zone_offsets.hpp"

namespace mov::app {
namespace {

[[nodiscard]] const view::ShownSeries& shown(const ChartSeries& s) noexcept {
  return *s.series;
}

[[nodiscard]] std::vector<view::AxisGroup> overlay_panes(
    const std::vector<ChartSeries>& series) {
  return view::axis_groups(core::to_vector(
      series | std::views::transform([](const ChartSeries& s) {
        return view::axis_key(shown(s).series().meta(), s.owner);
      })));
}

[[nodiscard]] std::vector<view::AxisGroup> stacked_panes(
    const std::vector<ChartSeries>& series) {
  return view::member_panes(core::to_vector(
      series | std::views::transform([](const ChartSeries& s) {
        return view::MemberAxis{shown(s).series().meta(), s.owner};
      })));
}

}  // namespace

int swatch_of(const ChartColor& color) {
  return std::visit(
      core::Overloaded{
          [](view::SeriesColor c) { return int{c.index}; },
          [](view::CompareSlot s) { return static_cast<int>(s.index()); }},
      color);
}

QString letter_of(const ChartColor& color) {
  const auto* const slot = std::get_if<view::CompareSlot>(&color);
  return slot == nullptr ? QString{} : QString{QLatin1Char{slot->letter()}};
}

bool same_series(const ChartSeries& a, const ChartSeries& b) {
  return a.owner == b.owner and a.label == b.label and
         a.series->role() == b.series->role() and
         a.series->series().meta().quantity() ==
             b.series->series().meta().quantity();
}

std::vector<bool> kept_visibility(std::span<const ChartSeries> next,
                                  std::span<const ChartSeries> before,
                                  const std::vector<bool>& visible) {
  return core::to_vector(
      next | std::views::transform([&](const ChartSeries& s) -> bool {
        const auto was = std::ranges::find_if(
            before, [&](const ChartSeries& b) { return same_series(b, s); });
        return was == before.end()
                   ? s.starts_visible
                   : visible[static_cast<std::size_t>(was - before.begin())];
      }));
}

std::expected<ChartContent, ZoneDoesNotCover> ChartContent::make(Fields f) {
  assert(std::ranges::all_of(
      f.series, [](const ChartSeries& s) { return s.series != nullptr; }));
  if (f.span and not f.zone.covers().contains(*f.span)) {
    return std::unexpected{ZoneDoesNotCover{.span = *f.span}};
  }
  ChartContent content;
  content.overlay_ = overlay_panes(f.series);
  content.stacked_ = stacked_panes(f.series);
  content.series_ = std::move(f.series);
  content.zone_ = std::move(f.zone);
  content.span_ = f.span;
  return content;
}

ChartContent content_in_zone(std::vector<ChartSeries> series,
                             const QTimeZone& zone,
                             const std::optional<core::TimeRange>& span) {
  return ChartContent::make({.series = std::move(series),
                             .zone = span ? zone_offsets(zone, *span)
                                          : view::ZoneOffsets::utc(),
                             .span = span})
      .value();
}

std::optional<core::Time::duration> ChartContent::smallest_step() const {
  const auto steps = core::filter_map(
      series_, [](const ChartSeries& s) { return shown(s).plot().step(); });
  return steps.empty() ? std::nullopt : std::optional{std::ranges::min(steps)};
}

}  // namespace mov::app
