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
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/view/decimate.hpp"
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
                       ? std::optional{Crosshair{
                             .at = k.at,
                             .x = viewport.fraction_of(k.at) * drawing.width_px,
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

/// The sample a series has under the crosshair.
struct Found {
  Time at;
  core::Sample sample;
};

[[nodiscard]] std::optional<Found> found_at(const view::ShownSeries& series,
                                            Time at,
                                            Time::duration half_column) {
  const core::TimeSeries& s = series.series();
  const auto index = view::nearest_time(
      s.times(), at, std::max(half_column, step_of(series) / 2));
  if (not index) {
    return std::nullopt;
  }
  return Found{.at = s.times()[*index], .sample = s.samples()[*index]};
}

[[nodiscard]] ReadoutState state_of(const std::optional<Found>& found,
                                    view::SeriesRole role, Time now) {
  if (not found) {
    return ReadoutState::no_sample;
  }
  if (found->sample.is_value()) {
    return ReadoutState::value;
  }
  if (found->at > now and role != view::SeriesRole::predicted) {
    return ReadoutState::no_sample;
  }
  return found->sample.is_dry() ? ReadoutState::dry : ReadoutState::missing;
}

[[nodiscard]] std::optional<core::Unit> unit_of(const ChartContent& content,
                                                std::size_t series) {
  return content.series()[series].series->series().meta().unit();
}

/// The digits of a value of pane `row`: the finest among the panes of its
/// unit, so that the values of one unit line up.
[[nodiscard]] view::LabelNotation notation_of(const ChartContent& content,
                                              const Drawing& drawing,
                                              std::size_t row) {
  view::LabelNotation notation = drawing.panes[row].notation;
  const auto unit = unit_of(content, drawing.panes[row].key);
  for (const PaneDrawing& other : drawing.panes) {
    if (unit_of(content, other.key) == unit) {
      notation = view::refined(notation, other.notation);
    }
  }
  return notation;
}

[[nodiscard]] QString text_of(ReadoutState state, const QString& value) {
  switch (state) {
    case ReadoutState::no_cursor:
      break;
    case ReadoutState::value:
      return value;
    case ReadoutState::missing:
      return QStringLiteral("Missing");
    case ReadoutState::dry:
      return QStringLiteral("Dry");
    case ReadoutState::no_sample:
      return QStringLiteral("—");
  }
  return {};
}

/// A row's part of the sentence: "Observed 0.589 m", "Observed missing".
[[nodiscard]] QString spoken(const ReadoutRow& row) {
  switch (row.state) {
    case ReadoutState::no_cursor:
    case ReadoutState::value:
      return QStringLiteral("%1 %2").arg(row.label, row.text);
    case ReadoutState::missing:
      return QStringLiteral("%1 missing").arg(row.label);
    case ReadoutState::dry:
      return QStringLiteral("%1 dry").arg(row.label);
    case ReadoutState::no_sample:
      break;
  }
  return QStringLiteral("%1 no value").arg(row.label);
}

/// What every series is read from.
struct Reading {
  const ChartContent& content;
  const Drawing& drawing;
  Crosshair crosshair;
  Time now;
  const QLocale& locale;
};

/// Fills in what series `index`, drawn in pane `row`, has under the
/// crosshair.
void read(ReadoutRow& out, const Reading& from, std::size_t index,
          std::size_t row) {
  const view::ShownSeries& series = *from.content.series()[index].series;
  const view::Viewport& viewport = from.drawing.viewport;
  const auto found =
      found_at(series, from.crosshair.at, from.drawing.half_column);
  out.state = state_of(found, series.role(), from.now);
  const std::optional<double> value =
      found ? found->sample.value() : std::nullopt;
  out.text = text_of(out.state,
                     value ? chart_words::quantity(
                                 from.locale, *value,
                                 notation_of(from.content, from.drawing, row),
                                 unit_of(from.content, index))
                           : QString{});
  const PaneDrawing& pane = from.drawing.panes[row];
  if (value and pane.height_px > 0.0 and
      viewport.window().contains(found->at)) {
    out.dot = ReadoutDot{
        .pane = row,
        .x = viewport.fraction_of(found->at) * from.drawing.width_px,
        .y = (1.0 - pane.range.fraction_of(*value)) * pane.height_px};
  }
}

/// Every series' row, nothing read yet.
[[nodiscard]] std::vector<ReadoutRow> unread_rows(
    const ChartContent& content, const std::vector<bool>& visible) {
  std::vector<ReadoutRow> rows;
  rows.reserve(content.series().size());
  for (std::size_t i = 0; i < content.series().size(); ++i) {
    const ChartSeries& s = content.series()[i];
    rows.push_back(
        {.label = s.label,
         .swatch = swatch_of(s.color),
         .letter = letter_of(s.color),
         .predicted = s.series->role() == view::SeriesRole::predicted,
         .visible = visible[i],
         .drawn = false,
         .state = ReadoutState::no_cursor,
         .text = {},
         .dot = std::nullopt});
  }
  return rows;
}

[[nodiscard]] ChartCursor cursor_words(const ChartContent& content,
                                       const Drawing& drawing,
                                       const Crosshair& crosshair,
                                       std::span<const ReadoutRow> rows,
                                       const QLocale& locale) {
  const QString time = chart_words::moment(
      locale, crosshair.at, content.zone(),
      chart_words::year_for(drawing.viewport.span(), content.zone()));
  QStringList read;
  for (const ReadoutRow& row : rows) {
    if (row.drawn) {
      read << spoken(row);
    }
  }
  return {.shown = true,
          .keyed = crosshair.keyed,
          .x = crosshair.x,
          .time_text = time,
          .description = read.isEmpty()
                             ? time
                             : QStringLiteral("%1: %2").arg(
                                   time, read.join(QStringLiteral(", ")))};
}

}  // namespace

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
      out.rows[index].drawn = true;
      if (crosshair) {
        read(out.rows[index],
             {.content = content,
              .drawing = *drawing,
              .crosshair = *crosshair,
              .now = now,
              .locale = locale},
             index, row);
      }
    }
  }
  if (crosshair) {
    out.cursor = cursor_words(content, *drawing, *crosshair, out.rows, locale);
  }
  if (drawing->width_px > 0.0 and
      now_and_window(drawing->viewport.window(), now).inside) {
    out.now = {.shown = true,
               .x = drawing->viewport.fraction_of(now) * drawing->width_px};
  }
  return out;
}

std::optional<std::size_t> primary_series(const ChartContent& content,
                                          const std::vector<bool>& visible,
                                          core::TimeRange window) {
  std::optional<std::size_t> first_shown;
  for (std::size_t i = 0; i < content.series().size(); ++i) {
    if (not visible[i]) {
      continue;
    }
    if (view::visible_range(content.series()[i].series->plot(), window)) {
      return i;
    }
    first_shown = first_shown.value_or(i);
  }
  return first_shown;
}

}  // namespace mov::app
