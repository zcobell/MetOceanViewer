// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/chart/line_geometry.hpp"

#include <QList>
#include <QPointF>
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <optional>

namespace mov::ui {
namespace {

/// Places are kept this near the plot: a value 1e300 times the axis would
/// leave no digits to cut its segment with, or be infinite. A segment to a
/// place this far up looks vertical, as it would to the true one.
constexpr double farthest = 1e9;

/// (value - min) / (max - min), as view::PlotRange::fraction_of has it: the
/// differences may pass the largest double.
[[nodiscard]] double fraction(double value, double min, double max) noexcept {
  const double width = max - min;
  const double from_min = value - min;
  return std::isfinite(width) and std::isfinite(from_min)
             ? from_min / width
             : ((value / 2.0) - (min / 2.0)) / ((max / 2.0) - (min / 2.0));
}

struct Segment {
  QPointF from;
  QPointF to;
};

/// The part of a segment inside [-overhang, 1 + overhang] in x and y
/// (Liang-Barsky); nullopt when none is. An end that is inside stays exactly.
[[nodiscard]] std::optional<Segment> cut(const Segment& s) noexcept {
  const QPointF d = s.to - s.from;
  double enters = 0.0;
  double leaves = 1.0;
  for (const auto& [start, change] :
       {std::array{s.from.x(), d.x()}, std::array{s.from.y(), d.y()}}) {
    if (change == 0.0) {
      if (start < -overhang or start > 1.0 + overhang) {
        return std::nullopt;
      }
      continue;
    }
    const double at_low = (-overhang - start) / change;
    const double at_high = (1.0 + overhang - start) / change;
    enters = std::max(enters, std::min(at_low, at_high));
    leaves = std::min(leaves, std::max(at_low, at_high));
  }
  if (enters > leaves) {
    return std::nullopt;
  }
  return Segment{.from = enters > 0.0 ? s.from + (d * enters) : s.from,
                 .to = leaves < 1.0 ? s.from + (d * leaves) : s.to};
}

}  // namespace

QPointF place(const PlotAxes& axes, QPointF sample) noexcept {
  return {fraction(sample.x(), axes.start_ms, axes.end_ms),
          std::clamp(fraction(sample.y(), axes.min_value, axes.max_value),
                     -farthest, farthest)};
}

QList<QPointF> visible_part(const PlotAxes& axes, const QList<QPointF>& line) {
  // [inside, after): the samples in the window.
  const auto inside = std::partition_point(
      line.cbegin(), line.cend(),
      [&](const QPointF& p) { return p.x() < axes.start_ms; });
  const auto after = std::partition_point(
      inside, line.cend(),
      [&](const QPointF& p) { return p.x() <= axes.end_ms; });
  const auto cut_between = [&](const QPointF& a, const QPointF& b) {
    return cut({.from = place(axes, a), .to = place(axes, b)});
  };

  if (inside == after) {
    if (inside == line.cbegin() or inside == line.cend()) {
      return {};
    }
    const auto across = cut_between(*std::prev(inside), *inside);
    return across ? QList{across->from, across->to} : QList<QPointF>{};
  }
  QList<QPointF> places;
  places.reserve(std::distance(inside, after) + 2);
  if (inside != line.cbegin()) {
    if (const auto entry = cut_between(*std::prev(inside), *inside)) {
      places.push_back(entry->from);
    }
  }
  std::transform(inside, after, std::back_inserter(places),
                 [&](const QPointF& p) { return place(axes, p); });
  if (after != line.cend()) {
    if (const auto exit = cut_between(*std::prev(after), *after)) {
      places.push_back(exit->to);
    }
  }
  return places;
}

}  // namespace mov::ui
