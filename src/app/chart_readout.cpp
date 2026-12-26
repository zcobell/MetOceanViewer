// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_readout.hpp"

#include <QLocale>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/view/plot_series.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/time_steps.hpp"
#include "mov/view/value_axis.hpp"
#include "mov/view/viewport.hpp"

namespace mov::app {
namespace {

using core::Time;

/// The crosshair in a drawing.
struct Crosshair {
  Time at;
  double x;
  bool keyed;
};

/// nullopt without one, for one outside the window, and before the plot has
/// a width.
[[nodiscard]] std::optional<Crosshair> crosshair_in(
    const Drawing& drawing, const view::Cursor& cursor) {
  if (not(drawing.width_px > 0.0)) {
    return std::nullopt;
  }
  const view::Viewport& viewport = drawing.viewport;
  return std::visit(
      core::Overloaded{
          [](view::NoCursor) { return std::optional<Crosshair>{}; },
          [&](view::PointerAt p) {
            return std::optional{Crosshair{.at = viewport.time_at(p.fraction),
                                           .x = p.fraction * drawing.width_px,
                                           .keyed = false}};
          },
          [&](view::KeyedAt k) {
            return viewport.window().contains(k.at)
                       ? std::optional{Crosshair{.at = k.at,
                                                 .x = drawing.x_of(k.at),
                                                 .keyed = true}}
                       : std::nullopt;
          }},
      cursor);
}

/// The series' step. The median one is not kept for a series with fewer
/// than two values (a gauge out for the whole range), whose Missing samples
/// the crosshair must still find: their mean step then.
[[nodiscard]] Time::duration step_of(const view::ShownSeries& series) {
  const std::span<const Time> times = series.series().times();
  if (times.size() < 2) {
    return Time::duration::zero();
  }
  return series.plot().step().value_or(
      view::step_between(times.front(), times.back()) /
      static_cast<Time::duration::rep>(times.size() - 1));
}

/// What a series has under the crosshair.
struct Found {
  Time at;
  core::Sample sample;
  /// Read from the line, not from a sample under the crosshair: its time is
  /// said with it.
  bool from_line;
};

[[nodiscard]] std::optional<Found> found_at(const view::ShownSeries& series,
                                            Time at,
                                            Time::duration half_column) {
  const core::TimeSeries& s = series.series();
  const auto index = view::nearest_time(
      s.times(), at, std::max(half_column, step_of(series) / 2));
  if (not index or s.samples()[*index].is_missing()) {
    const view::PlotSeries& plot = series.plot();
    if (const auto value = plot.nearest_on_line(at)) {
      return Found{.at = plot.times()[*value],
                   .sample = core::finite_or_missing(plot.values()[*value]),
                   .from_line = true};
    }
  }
  return index.transform([&s](std::size_t i) {
    return Found{
        .at = s.times()[i], .sample = s.samples()[i], .from_line = false};
  });
}

[[nodiscard]] std::optional<core::Unit> unit_of(const ChartContent& content,
                                                std::size_t series) {
  return content.series()[series].series->series().meta().unit();
}

/// The digits of a value of `pane`: the finest among the panes of its
/// unit, so that the values of one unit line up.
[[nodiscard]] view::LabelNotation notation_of(const ChartContent& content,
                                              const Drawing& drawing,
                                              const PaneDrawing& pane) {
  const auto unit = unit_of(content, pane.key);
  const auto of_this_unit = [&](const PaneDrawing& other) {
    return unit_of(content, other.key) == unit;
  };
  return std::ranges::fold_left(
      drawing.panes | std::views::filter(of_this_unit) |
          std::views::transform(&PaneDrawing::notation),
      pane.notation, view::refined);
}

/// What every series is read from.
struct Reading {
  const ChartContent& content;
  const Drawing& drawing;
  Crosshair crosshair;
  Time now;
  const QLocale& locale;
};

/// What one series reads.
struct Read {
  ReadoutState state;
  QString text;
  std::optional<ReadoutDot> dot;
};

/// Series `index` of the content, drawn in pane `row`.
[[nodiscard]] Read read(const Reading& from, std::size_t index,
                        std::size_t row) {
  const view::ShownSeries& series = *from.content.series()[index].series;
  const auto found =
      found_at(series, from.crosshair.at, from.drawing.half_column);
  const ReadoutState state =
      found ? sample_state(found->sample, found->at, series.role(), from.now)
            : ReadoutState::no_sample;
  const std::optional<double> value =
      found ? found->sample.value() : std::nullopt;
  if (not value) {
    return {.state = state,
            .text = chart_words::reading(state, {}),
            .dot = std::nullopt};
  }
  const PaneDrawing& pane = from.drawing.panes[row];
  const QString text = chart_words::with_datum(
      from.content.series()[index],
      chart_words::quantity(from.locale, *value,
                            notation_of(from.content, from.drawing, pane),
                            unit_of(from.content, index)));
  const bool on_plot = pane.height_px > 0.0 and
                       from.drawing.viewport.window().contains(found->at);
  return {.state = state,
          .text = found->from_line ? chart_words::value_at(
                                         from.locale, text, found->at,
                                         from.crosshair.at, from.content.zone())
                                   : text,
          .dot = on_plot ? std::optional{ReadoutDot{
                               .pane = row,
                               .x = from.drawing.x_of(found->at),
                               .y = pane.y_of(*value)}}
                         : std::nullopt};
}

/// Every series' row, nothing read yet.
[[nodiscard]] std::vector<ReadoutRow> unread_rows(
    const ChartContent& content, const std::vector<bool>& visible) {
  return core::to_vector(std::views::zip(content.series(), visible) |
                         std::views::transform([](const auto& line) {
                           const auto& [s, shown] = line;
                           return ReadoutRow{
                               .label = s.label,
                               .swatch = swatch_of(s.color),
                               .letter = letter_of(s.color),
                               .predicted = s.series->role() ==
                                            view::SeriesRole::predicted,
                               .visible = shown,
                               .drawn = false,
                               .state = ReadoutState::none,
                               .text = {},
                               .dot = std::nullopt};
                         }));
}

[[nodiscard]] ChartCursor cursor_words(const ChartContent& content,
                                       const Drawing& drawing,
                                       const Crosshair& crosshair,
                                       std::span<const ReadoutRow> rows,
                                       const QLocale& locale) {
  const QString time = chart_words::moment(
      locale, crosshair.at, content.zone(),
      chart_words::year_for(drawing.viewport.span(), content.zone()));
  const std::vector<QString> read = core::filter_map(
      std::views::zip(rows, content.series()), [](const auto& line) {
        const auto& [row, series] = line;
        return row.drawn ? std::optional{chart_words::spoken(
                               chart_words::name(series), row.state, row.text)}
                         : std::nullopt;
      });
  return {.shown = true,
          .keyed = crosshair.keyed,
          .x = crosshair.x,
          .time_text = time,
          .description = chart_words::spoken_at(
              time, QStringList{read.begin(), read.end()})};
}

}  // namespace

ReadoutState sample_state(const core::Sample& sample, Time at,
                          view::SeriesRole role, Time now) {
  if (sample.is_value()) {
    return ReadoutState::value;
  }
  if (at > now and role != view::SeriesRole::predicted) {
    return ReadoutState::no_sample;
  }
  return sample.is_dry() ? ReadoutState::dry : ReadoutState::missing;
}

Readout make_readout(const ChartContent& content,
                     const std::vector<bool>& visible, const Drawing* drawing,
                     const view::Cursor& cursor, Time now,
                     const QLocale& locale) {
  Readout out{.cursor = {}, .now = {}, .rows = unread_rows(content, visible)};
  if (drawing == nullptr) {
    return out;
  }
  const auto crosshair = crosshair_in(*drawing, cursor);
  for (std::size_t row = 0; row < drawing->panes.size(); ++row) {
    for (const std::size_t index : drawing->panes[row].series) {
      ReadoutRow& series = out.rows[index];
      series.drawn = true;
      if (crosshair) {
        Read found = read({.content = content,
                           .drawing = *drawing,
                           .crosshair = *crosshair,
                           .now = now,
                           .locale = locale},
                          index, row);
        series.state = found.state;
        series.text = std::move(found.text);
        series.dot = found.dot;
      }
    }
  }
  if (crosshair) {
    out.cursor = cursor_words(content, *drawing, *crosshair, out.rows, locale);
  }
  if (drawing->width_px > 0.0 and
      now_and_window(drawing->viewport.window(), now).inside) {
    out.now = {.shown = true, .x = drawing->x_of(now)};
  }
  return out;
}

}  // namespace mov::app
