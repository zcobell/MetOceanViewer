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
#include <functional>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/axis_key.hpp"
#include "mov/view/column_grid.hpp"
#include "mov/view/decimate.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/tick_space.hpp"
#include "mov/view/time_ticks.hpp"
#include "mov/view/value_axis.hpp"

namespace mov::app {
namespace {

[[nodiscard]] double length_or_zero(double px) noexcept {
  return std::isfinite(px) and px > 0.0 ? px : 0.0;
}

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

[[nodiscard]] SeriesLines lines_of(const view::PlotSeries& series,
                                   const view::ColumnGrid& grid) {
  const view::Decimated d = view::decimate(series, grid);
  SeriesLines out{.lines = {}, .markers = to_points(d.markers)};
  out.lines.reserve(static_cast<qsizetype>(d.ends.size()));
  for (std::size_t k = 0; k < d.ends.size(); ++k) {
    out.lines.push_back(to_points(d.line(k)));
  }
  return out;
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

[[nodiscard]] std::vector<std::size_t> shown_of(
    const view::AxisGroup& group, const std::vector<bool>& visible) {
  return core::to_vector(group.series | std::views::filter([&](std::size_t i) {
                           return visible[i];
                         }));
}

[[nodiscard]] bool is_difference(const view::AxisGroup& group) {
  return group.key.quantity() == core::QuantityId{core::Quantity::difference};
}

[[nodiscard]] const core::SeriesMeta& first_meta(const ChartContent& content,
                                                 const view::AxisGroup& group) {
  return content.series()[group.series.front()].series->series().meta();
}

/// From the axis' quantity, so that a pane of a prediction alone is still
/// "Water level".
[[nodiscard]] QString pane_title(const ChartContent& content,
                                 const view::AxisGroup& group) {
  if (is_difference(group)) {
    return QStringLiteral("Residual");
  }
  const auto* const known = std::get_if<core::Quantity>(&group.key.quantity());
  return known != nullptr ? chart_words::from_utf8(core::info(*known).long_name)
                          : QString::fromStdString(view::quantity_title(
                                first_meta(content, group)));
}

/// The pixels a pane keeps free at its top. Only the first has something
/// there.
[[nodiscard]] double headroom_px(const DrawingInputs& in, bool first_pane,
                                 NowAndWindow now) {
  if (not first_pane) {
    return 0.0;
  }
  if (not in.viewport.at_full_span()) {
    return in.geometry.zoom_pill_px;
  }
  return now.inside ? in.geometry.now_label_px : 0.0;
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

[[nodiscard]] PaneDrawing pane_drawing(const DrawingInputs& in,
                                       const view::AxisGroup& group,
                                       std::size_t row, NowAndWindow now) {
  const std::size_t key = group.series.front();
  std::vector<std::size_t> series = shown_of(group, in.visible);
  const double height =
      row < static_cast<std::size_t>(in.geometry.pane_heights_px.size())
          ? in.geometry.pane_heights_px[static_cast<qsizetype>(row)]
          : 0.0;
  const auto values = values_in(in.content, series, in.viewport.window());
  const view::PlotRange fitted =
      view::autoscale(values)
          .or_else([&] { return previous_range(in.previous, key); })
          .value_or(view::PlotRange::initial());
  // No height yet: a fraction that is not finite, which leaves the range.
  const view::PlotRange range =
      view::with_headroom(fitted, headroom_px(in, row == 0, now) / height);
  const view::ValueTicks ticks = view::value_ticks(
      range, {.extent_px = height,
              .min_spacing_px = in.geometry.min_value_spacing_px});

  std::vector<ValueTickMark> marks;
  if (height > 0.0) {
    marks = core::to_vector(
        ticks.values() | std::views::transform([&](double value) {
          return ValueTickMark{
              .y = (1.0 - range.fraction_of(value)) * height,
              .text = chart_words::number(in.locale, value, ticks.notation()),
              .zero_line = is_difference(group) and value == 0.0};
        }));
  }
  return {.key = key,
          .series = std::move(series),
          .height_px = height,
          .fitted = fitted,
          .range = range,
          .ticks = std::move(marks),
          .notation = view::value_notation(ticks),
          .title = pane_title(in.content, group),
          .unit = QString::fromStdString(
              view::unit_line(first_meta(in.content, group))),
          .empty_text = not values and now.ends_later
                            ? QStringLiteral("No observations yet")
                            : QString{}};
}

}  // namespace

NowAndWindow now_and_window(core::TimeRange window, core::Time now) noexcept {
  return {.inside = window.contains(now), .ends_later = now < window.end()};
}

SurfaceGeometry sanitized(SurfaceGeometry geometry) {
  for (double* const px :
       {&geometry.width_px, &geometry.min_tick_spacing_px,
        &geometry.min_value_spacing_px, &geometry.zoom_pill_px,
        &geometry.now_label_px, &geometry.overview_width_px}) {
    *px = length_or_zero(*px);
  }
  std::ranges::transform(geometry.pane_heights_px,
                         geometry.pane_heights_px.begin(), length_or_zero);
  if (length_or_zero(geometry.device_pixel_ratio) == 0.0) {
    geometry.device_pixel_ratio = 1.0;
  }
  return geometry;
}

Drawing make_drawing(const DrawingInputs& in) {
  const core::TimeRange window = in.viewport.window();
  const NowAndWindow now = now_and_window(window, in.now);
  const double width = in.geometry.width_px;
  const std::vector<view::AxisGroup> groups =
      view::shown_groups(in.content.panes(in.layout), in.visible);
  const std::size_t drawn =
      std::min(groups.size(), in.max_panes.value_or(groups.size()));
  const view::ColumnGrid grid = view::ColumnGrid::make(
      window, columns(width, in.geometry.device_pixel_ratio));
  const view::TimeTicks ticks = view::time_ticks(
      window,
      {.extent_px = width, .min_spacing_px = in.geometry.min_tick_spacing_px},
      in.content.zone());

  Drawing drawing{
      .viewport = in.viewport,
      .now = now,
      .width_px = width,
      .half_column = grid.column_duration() / 2,
      .panes = {},
      .omitted_panes = {},
      .series = std::vector<SeriesLines>(in.content.series().size()),
      .ticks = core::to_vector(
          ticks.ticks() | std::views::transform([&](const view::TimeTick& t) {
            return TimeTickMark{
                .x = t.x,
                .text = chart_words::tick(in.locale, t, in.content.zone()),
                .names_date = t.label != view::TickLabel::time};
          })),
      .step = ticks.step(),
      .zone = chart_words::zone_names(window, in.content.zone())};
  for (std::size_t row = 0; row < drawn; ++row) {
    drawing.panes.push_back(pane_drawing(in, groups[row], row, now));
    if (width > 0.0) {
      for (const std::size_t i : drawing.panes.back().series) {
        drawing.series[i] =
            lines_of(in.content.series()[i].series->plot(), grid);
      }
    }
  }
  for (const view::AxisGroup& group : groups | std::views::drop(drawn)) {
    drawing.omitted_panes << pane_title(in.content, group);
  }
  return drawing;
}

Overview make_overview(const ChartContent& content,
                       const std::vector<bool>& visible, double width_px,
                       double device_pixel_ratio) {
  Overview overview;
  const std::vector<view::AxisGroup> groups =
      view::shown_groups(content.panes(PaneLayout::overlay), visible);
  if (not content.span() or groups.empty() or not(width_px > 0.0)) {
    return overview;
  }
  const std::vector<std::size_t> shown = shown_of(groups.front(), visible);
  const view::ColumnGrid grid = view::ColumnGrid::make(
      *content.span(), columns(width_px, device_pixel_ratio));
  overview.series.resize(content.series().size());
  for (const std::size_t i : shown) {
    overview.series[i] = lines_of(content.series()[i].series->plot(), grid);
  }
  const view::PlotRange range =
      view::autoscale(values_in(content, shown, *content.span()))
          .value_or(view::PlotRange::initial());
  overview.axis = {.min_value = range.min(), .max_value = range.max()};
  return overview;
}

}  // namespace mov::app
