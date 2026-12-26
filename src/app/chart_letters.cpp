// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_letters.hpp"

#include <QList>
#include <QPointF>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <vector>

#include "mov/app/chart_drawing.hpp"
#include "mov/core/present.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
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
  return QPointF{window.end, std::lerp(before.y(), after->y(), share)};
}

/// The one farther right; nullopt is before all, and of two equal ones the
/// first stays.
[[nodiscard]] std::optional<QPointF> later(std::optional<QPointF> a,
                                           std::optional<QPointF> b) {
  return b and (not a or b->x() > a->x()) ? b : a;
}

/// Where a series ends in `window`, by the lines and markers drawn of it, in
/// their milliseconds and unit; nullopt when nothing of it is seen there.
[[nodiscard]] std::optional<QPointF> end_of(const SeriesLines& drawn,
                                            Span window) {
  const auto seen = [window](const QPointF& marker) {
    return window.begin <= marker.x() and marker.x() < window.end
               ? std::optional{marker}
               : std::nullopt;
  };
  const auto line_end = [window](const QList<QPointF>& line) {
    return last_seen(line, window);
  };
  return std::ranges::fold_left(
      drawn.markers | std::views::transform(seen),
      std::ranges::fold_left(drawn.lines | std::views::transform(line_end),
                             std::optional<QPointF>{}, later),
      later);
}

/// Where the leader of a line that ends at `end` begins: there, or at the
/// pane's edge where the line leaves the pane first. None for one that ends
/// well before the plot does or well outside the pane.
[[nodiscard]] std::optional<QPointF> leader_of(const Drawing& drawing,
                                               const PaneDrawing& pane,
                                               QPointF end, double scale) {
  const double y = std::clamp(end.y(), 0.0, pane.height_px);
  const bool joined =
      drawing.width_px - end.x() <= view::letter_column_px * scale and
      std::abs(end.y() - y) <= view::letter_disc_px * scale;
  return joined ? std::optional{QPointF{end.x(), y}} : std::nullopt;
}

/// Where a lettered series ends, in pixels from the top left of the plot.
struct LineEnd {
  std::size_t series;
  QPointF at;
};

/// The ends of the lettered series seen in `pane`.
[[nodiscard]] std::vector<LineEnd> ends_in(const Drawing& drawing,
                                           const PaneDrawing& pane) {
  const Span window = span_of(drawing.viewport.window());
  const auto lettered_end = [&](std::size_t index) -> std::optional<LineEnd> {
    const SeriesLines& drawn = drawing.series[index];
    if (drawn.series.letter.isEmpty()) {
      return std::nullopt;
    }
    return end_of(drawn, window).transform([&](const auto& end) {
      return LineEnd{.series = index, .at = drawing.place(pane, end)};
    });
  };
  return core::present(pane.series | std::views::transform(lettered_end));
}

}  // namespace

std::vector<LineLetter> line_letters(const Drawing& drawing, double scale) {
  std::vector<LineLetter> out;
  for (std::size_t row = 0; row < drawing.panes.size(); ++row) {
    const PaneDrawing& pane = drawing.panes[row];
    const std::vector<LineEnd> ends = ends_in(drawing, pane);
    const auto places = view::spread_labels(
        core::to_vector(ends |
                        std::views::transform([scale](const LineEnd& end) {
                          return end.at.y() / scale;
                        })),
        pane.height_px / scale);
    if (not places) {
      continue;
    }
    for (const auto& [end, y] : std::views::zip(ends, *places)) {
      const auto& series = drawing.series[end.series].series;
      out.push_back({.series = end.series,
                     .pane = row,
                     .swatch = series.swatch,
                     .letter = series.letter,
                     .y = y * scale,
                     .leader_from = leader_of(drawing, pane, end.at, scale)});
    }
  }
  std::ranges::sort(out, {}, &LineLetter::series);
  return out;
}

}  // namespace mov::app
