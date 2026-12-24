// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_content.hpp"

#include <QChar>
#include <QString>
#include <algorithm>
#include <cassert>
#include <expected>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/overloaded.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/axis_key.hpp"
#include "mov/view/chart_span.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/series_display.hpp"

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

/// Whether `outer` holds all of `inner`.
[[nodiscard]] bool holds(core::TimeRange outer, core::TimeRange inner) {
  return outer.begin() <= inner.begin() and inner.end() <= outer.end();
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

std::expected<ChartContent, ZoneDoesNotCover> ChartContent::make(Fields f) {
  assert(std::ranges::all_of(
      f.series, [](const ChartSeries& s) { return s.series != nullptr; }));
  const std::optional<core::TimeRange> span =
      view::chart_span(f.requested, f.series | std::views::transform(shown));
  if (span and not holds(f.zone.covers(), *span)) {
    return std::unexpected{ZoneDoesNotCover{.span = *span}};
  }
  ChartContent content;
  content.overlay_ = overlay_panes(f.series);
  content.stacked_ = stacked_panes(f.series);
  content.series_ = std::move(f.series);
  content.zone_ = std::move(f.zone);
  content.span_ = span;
  return content;
}

std::optional<core::Time::duration> ChartContent::smallest_step() const {
  std::optional<core::Time::duration> smallest;
  for (const ChartSeries& s : series_) {
    if (const auto step = shown(s).plot().step()) {
      smallest = std::min(*step, smallest.value_or(*step));
    }
  }
  return smallest;
}

}  // namespace mov::app
