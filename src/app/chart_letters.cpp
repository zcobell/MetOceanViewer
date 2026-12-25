// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_letters.hpp"

#include <QList>
#include <QPointF>
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/app/chart_drawing.hpp"
#include "mov/core/time.hpp"
#include "mov/view/letter_column.hpp"

namespace mov::app {
namespace {

/// A window as the x of SeriesLines.
struct Span {
  double begin;
  double end;
};

[[nodiscard]] Span span_of(core::TimeRange window) {
  const auto ms = [](core::Time t) {
    return static_cast<double>(t.time_since_epoch().count());
  };
  return {.begin = ms(window.begin()), .end = ms(window.end())};
}

/// The last of `line` that is seen in `window`: a point of it, or, where the
/// line runs on, the place where it crosses the window's end. nullopt for a
/// line outside.
[[nodiscard]] std::optional<QPointF> last_seen(const QList<QPointF>& line,
                                               Span window) {
  const auto after =
      std::ranges::lower_bound(line, window.end, {}, &QPointF::x);
  if (after == line.begin()) {
    return std::nullopt;
  }
  const QPointF before = *std::prev(after);
  if (after == line.end()) {
    return before.x() >= window.begin ? std::optional{before} : std::nullopt;
  }
  const double share = (window.end - before.x()) / (after->x() - before.x());
  return QPointF{window.end, before.y() + (share * (after->y() - before.y()))};
}

/// Where a series ends in `window`, by the lines and markers drawn of it, in
/// their milliseconds and unit; nullopt when nothing of it is seen there.
[[nodiscard]] std::optional<QPointF> end_of(const SeriesLines& drawn,
                                            Span window) {
  std::optional<QPointF> end;
  const auto later = [&end](const std::optional<QPointF>& p) {
    if (p and (not end or p->x() > end->x())) {
      end = p;
    }
  };
  for (const QList<QPointF>& line : drawn.lines) {
    later(last_seen(line, window));
  }
  for (const QPointF& marker : drawn.markers) {
    if (window.begin <= marker.x() and marker.x() < window.end) {
      later(marker);
    }
  }
  return end;
}

/// The letters of pane `row`, each at its line's end.
[[nodiscard]] std::vector<LineLetter> letters_in(const Drawing& drawing,
                                                 std::size_t row,
                                                 double scale) {
  const PaneDrawing& pane = drawing.panes[row];
  const Span window = span_of(drawing.viewport.window());
  std::vector<LineLetter> letters;
  for (const std::size_t index : pane.series) {
    const SeriesLines& drawn = drawing.series[index];
    if (drawn.series.letter.isEmpty()) {
      continue;
    }
    if (const auto end = end_of(drawn, window)) {
      const QPointF at = drawing.place(pane, *end);
      const bool joined =
          drawing.width_px - at.x() <= view::letter_column_px * scale;
      letters.push_back(
          {.series = index,
           .pane = row,
           .swatch = drawn.series.swatch,
           .letter = drawn.series.letter,
           .y = at.y(),
           .leader_from = joined ? std::optional{at} : std::nullopt});
    }
  }
  return letters;
}

}  // namespace

std::vector<LineLetter> line_letters(const Drawing& drawing, double scale) {
  std::vector<LineLetter> out;
  for (std::size_t row = 0; row < drawing.panes.size(); ++row) {
    std::vector<LineLetter> letters = letters_in(drawing, row, scale);
    std::vector<double> ends;
    std::ranges::transform(letters, std::back_inserter(ends),
                           [scale](const LineLetter& l) { return l.y / scale; });
    const auto places =
        view::spread_labels(ends, drawing.panes[row].height_px / scale);
    if (not places) {
      continue;
    }
    for (auto&& [letter, y] : std::views::zip(letters, *places)) {
      letter.y = y * scale;
      out.push_back(std::move(letter));
    }
  }
  std::ranges::sort(out, {}, &LineLetter::series);
  return out;
}

}  // namespace mov::app
