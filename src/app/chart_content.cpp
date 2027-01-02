// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_content.hpp"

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

#include "mov/app/to_qstring.hpp"
#include "mov/app/zone_offsets.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/axis_key.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/zone_offsets.hpp"

namespace mov::app {
namespace {

[[nodiscard]] const view::ShownSeries& shown(const ChartSeries& s) noexcept {
  return *s.series;
}

[[nodiscard]] std::vector<view::AxisGroup> overlay_panes(
    const std::vector<ChartSeries>& series) {
  return view::axis_groups(
      core::to_vector(series | std::views::transform([](const ChartSeries& s) {
                        return view::axis_key(shown(s).series().meta(), s.owner,
                                              shown(s).surface());
                      })));
}

[[nodiscard]] std::vector<view::AxisGroup> stacked_panes(
    const std::vector<ChartSeries>& series) {
  return view::member_panes(
      core::to_vector(series | std::views::transform([](const ChartSeries& s) {
                        return view::MemberAxis{shown(s).series().meta(),
                                                s.owner, shown(s).surface()};
                      })));
}

}  // namespace

QString full_label(const ChartSeries& series) {
  const std::string& moved = shown(series).note().moved;
  return moved.empty()
             ? series.label
             : QStringLiteral("%1, %2").arg(series.label, to_qstring(moved));
}

view::LinePattern pattern_of(const ChartSeries& series) {
  return view::pattern_of(shown(series).role(), series.line);
}

bool same_series(const ChartSeries& a, const ChartSeries& b) {
  const auto is_run = [](const ChartSeries& s) {
    return std::holds_alternative<view::LayerColor>(s.color.kind());
  };
  return a.owner == b.owner and
         (a.label == b.label or (is_run(a) and is_run(b))) and
         a.series->role() == b.series->role() and
         a.series->series().meta().quantity() ==
             b.series->series().meta().quantity();
}

bool look_alike(std::span<const ChartSeries> a,
                std::span<const ChartSeries> b) {
  return std::ranges::equal(
      a, b, [](const ChartSeries& x, const ChartSeries& y) {
        return x.series == y.series and x.owner == y.owner and
               x.color == y.color and x.label == y.label and x.line == y.line;
      });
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

ChartContent ChartContent::with_debut(std::optional<Debut> debut) const {
  ChartContent content = *this;
  std::ranges::for_each(content.series_,
                        [&](ChartSeries& s) { s.debut = debut; });
  return content;
}

ChartContent ChartContent::with_line(view::LineStyle line) const {
  ChartContent content = *this;
  std::ranges::for_each(content.series_,
                        [line](ChartSeries& s) { s.line = line; });
  return content;
}

std::optional<core::Time::duration> ChartContent::smallest_step() const {
  const auto steps = core::filter_map(
      series_, [](const ChartSeries& s) { return shown(s).plot().step(); });
  return steps.empty() ? std::nullopt : std::optional{std::ranges::min(steps)};
}

}  // namespace mov::app
