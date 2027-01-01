// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_drawing.hpp"

#include <QList>
#include <QLocale>
#include <QPointF>
#include <QString>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_panes.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/app/plain_line.hpp"
#include "mov/app/to_list.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/axis_key.hpp"
#include "mov/view/column_grid.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/decimate.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/tick_space.hpp"
#include "mov/view/time_steps.hpp"
#include "mov/view/time_ticks.hpp"
#include "mov/view/value_axis.hpp"

namespace mov::app {
namespace {

/// The device pixel columns of a plot `width_px` wide.
[[nodiscard]] view::Columns columns(double width_px,
                                    double device_pixel_ratio) noexcept {
  return view::Columns::clamped(
      view::checked_count(std::ceil(width_px * device_pixel_ratio))
          .value_or(view::Columns::max_count));
}

[[nodiscard]] QPointF to_point(const view::PlotPoint& p) {
  return {static_cast<double>(p.t.time_since_epoch().count()), p.v};
}

[[nodiscard]] QList<QPointF> to_points(std::span<const view::PlotPoint> from) {
  QList<QPointF> points;
  points.reserve(static_cast<qsizetype>(from.size()));
  std::ranges::transform(from, std::back_inserter(points), to_point);
  return points;
}

/// Series `index` of `content` over the grid's columns, a plot's width.
[[nodiscard]] SeriesLines lines_of(const ChartContent& content,
                                   std::size_t index,
                                   const view::ColumnGrid& grid,
                                   core::TimeRange window, double width_px,
                                   view::LineWidths widths) {
  const ChartSeries& series = content.series()[index];
  const view::Decimated d = view::decimate(series.series->plot(), grid);
  const PaneSeries pane = pane_series(series, index);
  const auto swing = series.series->swing();
  const auto shown = view::step_between(window.begin(), window.end());
  return {.lines = to_list(std::views::iota(std::size_t{0}, d.ends.size()) |
                           std::views::transform([&d](std::size_t k) {
                             return to_points(d.line(k));
                           })),
          .markers = to_points(d.markers),
          .series = pane,
          .dense = not view::dashes_show(
              swing, shown, {.width_px = width_px, .line_px = widths.other}),
          .pattern = view::drawn_pattern(
              pane.pattern, swing, shown,
              {.width_px = width_px,
               .line_px = series.series->role() == view::SeriesRole::observed
                              ? widths.observed
                              : widths.other})};
}

/// What the series show of their values in the window, together.
[[nodiscard]] std::optional<core::ValueRange> values_in(
    const ChartContent& content, std::span<const std::size_t> series,
    core::TimeRange window) {
  return std::ranges::fold_left(
      series | std::views::transform([&](std::size_t i) {
        return view::visible_range(content.series()[i].series->plot(), window);
      }),
      std::optional<core::ValueRange>{},
      [](const auto& a, const auto& b) { return core::join(a, b); });
}

[[nodiscard]] bool is_difference(const view::AxisGroup& group) {
  return group.key.quantity() == core::QuantityId{core::Quantity::difference};
}

/// Whether the pane shows a series that is observed and none of them has a
/// sample from the window's start until now, not even a Missing one: nothing
/// is out, there is nothing to see yet.
[[nodiscard]] bool not_observed_yet(const ChartContent& content,
                                    std::span<const std::size_t> series,
                                    core::TimeRange window, core::Time now) {
  auto observed =
      series |
      std::views::transform([&](std::size_t i) -> const view::ShownSeries& {
        return *content.series()[i].series;
      }) |
      std::views::filter([](const view::ShownSeries& s) {
        return view::is_measured(s.role());
      });
  const auto has_sample = [&](const view::ShownSeries& s) {
    const std::span<const core::Time> times = s.series().times();
    const auto first = std::ranges::lower_bound(times, window.begin());
    return first != times.end() and *first <= now;
  };
  return now < window.end() and not std::ranges::empty(observed) and
         std::ranges::none_of(observed, has_sample);
}

/// Whether a line without a sample in the window runs through it.
[[nodiscard]] bool crossed(const SeriesLines& drawn, core::TimeRange window) {
  const double begin = to_point({.t = window.begin(), .v = 0.0}).x();
  const double end = to_point({.t = window.end(), .v = 0.0}).x();
  return std::ranges::any_of(drawn.lines, [&](const QList<QPointF>& line) {
    return line.front().x() < begin and line.back().x() >= end;
  });
}

/// What a pane says of `series`, of which nothing is drawn in the window.
[[nodiscard]] QString empty_text(const DrawingInputs& in,
                                 std::span<const std::size_t> series) {
  if (not_observed_yet(in.panes.content, series, in.viewport.window(),
                       in.now)) {
    return chart_words::nothing_observed_yet();
  }
  return in.viewport.at_full_span() ? chart_words::no_values_in_range()
                                    : chart_words::no_values_here();
}

/// The range the pane had in the drawing before.
[[nodiscard]] std::optional<view::PlotRange> previous_range(
    const Drawing* previous, std::size_t key) {
  if (previous == nullptr) {
    return std::nullopt;
  }
  const auto pane = std::ranges::find(previous->panes, key, &PaneDrawing::key);
  return pane == previous->panes.end() ? std::nullopt
                                       : std::optional{pane->fitted};
}

/// A stacked pane has one member's series: a compared station's is titled by
/// it, or six would have the same title. Every other pane is its axis'.
[[nodiscard]] QString title_of(const PaneChoice& panes,
                               const view::AxisGroup& group) {
  const ChartSeries& first = panes.content.series()[group.series.front()];
  return panes.layout == PaneLayout::stacked and first.color.has_letter()
             ? chart_words::station_pane_title(panes.content, group)
             : chart_words::pane_title(panes.content, group);
}

[[nodiscard]] PaneDrawing pane_drawing(const DrawingInputs& in,
                                       const ChosenPane& chosen,
                                       std::size_t row,
                                       const std::vector<SeriesLines>& drawn) {
  const ChartContent& content = in.panes.content;
  const view::AxisGroup& group = chosen.group;
  const std::size_t key = group.series.front();
  const double height =
      std::cmp_less(row, in.size.pane_heights_px.size())
          ? in.size.pane_heights_px[static_cast<qsizetype>(row)]
          : 0.0;
  const core::TimeRange window = in.viewport.window();
  const auto values = values_in(content, chosen.shown, window);
  const view::PlotRange fitted =
      view::autoscale(values)
          .or_else([&] { return previous_range(in.previous, key); })
          .value_or(view::PlotRange::initial());
  const bool shows_something =
      values or std::ranges::any_of(chosen.shown, [&](std::size_t i) {
        return crossed(drawn[i], window);
      });
  // No height yet: a fraction that is not finite, which leaves the range.
  const view::PlotRange range = view::with_headroom(
      fitted, (row == 0 ? in.size.free_top_px : 0.0) / height);
  const view::ValueTicks ticks = view::value_ticks(
      range,
      {.extent_px = height, .min_spacing_px = in.size.min_value_spacing_px});

  PaneDrawing pane{
      .key = key,
      .series = chosen.shown,
      .height_px = height,
      .fitted = fitted,
      .range = range,
      .ticks = {},
      .notation = view::value_notation(ticks),
      .title = title_of(in.panes, group),
      .unit = plain_line(
          view::unit_line(content.series()[key].series->series().meta())),
      .empty_text = shows_something ? QString{} : empty_text(in, chosen.shown)};
  if (height > 0.0) {
    pane.ticks = core::to_vector(
        ticks.values() | std::views::transform([&](double value) {
          return ValueTickMark{
              .y = pane.y_of(value),
              .text = chart_words::number(in.locale, value, ticks.notation()),
              .zero_line = is_difference(group) and value == 0.0};
        }));
  }
  return pane;
}

}  // namespace

PaneSeries pane_series(const ChartSeries& series, std::size_t index) {
  return {.index = static_cast<int>(index),
          .color = series.color,
          .observed = series.series->role() == view::SeriesRole::observed,
          .pattern = pattern_of(series),
          .debut = series.debut ? series.debut->serial : 0};
}

NowAndWindow now_and_window(core::TimeRange window, core::Time now) noexcept {
  return {.inside = window.contains(now), .ends_later = now < window.end()};
}

QPointF Drawing::place(const PaneDrawing& pane, QPointF point) const {
  // to_point's inverse: a whole number of milliseconds, which a double holds.
  const core::Time at{
      core::Time::duration{static_cast<core::Time::rep>(point.x())}};
  return {x_of(at), pane.y_of(point.y())};
}

Drawing make_drawing(const DrawingInputs& in) {
  const ChartContent& content = in.panes.content;
  const core::TimeRange window = in.viewport.window();
  const double width = in.size.width_px;
  const ChosenPanes panes = chosen_panes(in.panes);
  const view::ColumnGrid grid = view::ColumnGrid::make(
      window, columns(width, in.size.device_pixel_ratio));
  const view::TimeTicks ticks = view::time_ticks(
      window, {.extent_px = width, .spacing = in.size.time_labels},
      content.zone());

  Drawing drawing{
      .viewport = in.viewport,
      .now_in_window = now_and_window(window, in.now),
      .width_px = width,
      .half_column = grid.column_duration() / 2,
      .panes = {},
      .omitted_panes = {},
      .series = std::vector<SeriesLines>(content.series().size()),
      .ticks = core::to_vector(
          ticks.ticks() | std::views::transform([&](const view::TimeTick& t) {
            return TimeTickMark{
                .at = t.at,
                .x = t.x,
                .text = chart_words::tick(in.locale, t, content.zone()),
                .names_date = t.label != view::TickLabel::time};
          })),
      .step = ticks.step(),
      .zone = chart_words::zone_names(window, content.zone())};
  for (std::size_t row = 0; row < panes.drawn.size(); ++row) {
    if (width > 0.0) {
      for (const std::size_t i : panes.drawn[row].shown) {
        drawing.series[i] =
            lines_of(content, i, grid, window, width, in.size.line_widths);
      }
    }
    drawing.panes.push_back(
        pane_drawing(in, panes.drawn[row], row, drawing.series));
  }
  drawing.omitted_panes = to_list(
      panes.omitted | std::views::transform([&in](const ChosenPane& pane) {
        return title_of(in.panes, pane.group);
      }));
  return drawing;
}

Overview make_overview(const ChartContent& content,
                       const std::vector<bool>& visible,
                       const OverviewSize& size, const QLocale& locale) {
  Overview overview;
  if (not content.span() or not(size.width_px > 0.0)) {
    return overview;
  }
  const core::TimeRange span = *content.span();
  // The dates are the span's, whatever is shown of it.
  const view::TimeTicks ticks = view::time_ticks(
      span, {.extent_px = size.width_px, .spacing = size.time_labels},
      content.zone());
  const auto names_day = [](const view::TimeTick& tick) {
    return tick.label != view::TickLabel::time;
  };
  overview.dates =
      to_list(ticks.ticks() | std::views::filter(names_day) |
              std::views::transform([&](const view::TimeTick& tick) {
                return OverviewDate{
                    .x = tick.x,
                    .label = chart_words::tick(locale, tick, content.zone())};
              }));

  const ChosenPanes panes = chosen_panes({.content = content,
                                          .visible = visible,
                                          .layout = PaneLayout::overlay,
                                          .max_panes = 1});
  if (panes.drawn.empty()) {
    return overview;
  }
  const std::vector<std::size_t>& shown = panes.drawn.front().shown;
  const view::ColumnGrid grid = view::ColumnGrid::make(
      span, columns(size.width_px, size.device_pixel_ratio));
  overview.series.resize(content.series().size());
  for (const std::size_t i : shown) {
    overview.series[i] =
        lines_of(content, i, grid, span, size.width_px, size.line_widths);
  }
  const view::PlotRange range = view::autoscale(values_in(content, shown, span))
                                    .value_or(view::PlotRange::initial());
  overview.axis = {.min_value = range.min(), .max_value = range.max()};
  return overview;
}

}  // namespace mov::app
