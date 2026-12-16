// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "chart_data.hpp"

#include <QByteArray>
#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QModelIndex>
#include <QPointF>
#include <QString>
#include <QStringView>
#include <QTime>
#include <QVariant>
#include <QtGraphs/QXYSeries>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "bench_core.hpp"
#include "m4.hpp"

namespace mov::bench {

// ---- TickModel
// -----------------------------------------------------------------

int TickModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(ticks_.size());
}

QVariant TickModel::data(const QModelIndex& index, int role) const {
  if (not index.isValid() or index.row() < 0 or
      std::cmp_greater_equal(index.row(), ticks_.size())) {
    return {};
  }
  const TimeTick& tick = ticks_[static_cast<std::size_t>(index.row())];
  switch (role) {
    case position_role:
      return tick.position;
    case label_role:
      return tick.label;
    default:
      return {};
  }
}

QHash<int, QByteArray> TickModel::roleNames() const {
  return {{position_role, QByteArrayLiteral("position")},
          {label_role, QByteArrayLiteral("label")}};
}

void TickModel::set(std::vector<TimeTick> ticks) {
  const auto before = static_cast<int>(ticks_.size());
  const auto after = static_cast<int>(ticks.size());
  if (after > before) {
    beginInsertRows({}, before, after - 1);
    ticks_ = std::move(ticks);
    endInsertRows();
  } else if (after < before) {
    beginRemoveRows({}, after, before - 1);
    ticks_ = std::move(ticks);
    endRemoveRows();
  } else {
    ticks_ = std::move(ticks);
  }
  const int kept = std::min(before, after);
  if (kept > 0) {
    Q_EMIT dataChanged(index(0), index(kept - 1));
  }
}

// ---- Time ticks
// ----------------------------------------------------------------

namespace {

// A tick step: a fixed duration, or a number of calendar months.
struct TickStep {
  std::int64_t ms;
  int months;
  QStringView format;
};

constexpr std::int64_t minute_ms = 60'000;
constexpr std::int64_t hour_ms = 60 * minute_ms;
constexpr std::int64_t day_ms = 24 * hour_ms;
constexpr double min_tick_spacing_px = 90.0;
constexpr double average_month_ms = 30.44 * static_cast<double>(day_ms);
constexpr QStringView date_format = u"MMM d";

constexpr std::array tick_steps{
    TickStep{.ms = minute_ms, .months = 0, .format = u"HH:mm"},
    TickStep{.ms = 5 * minute_ms, .months = 0, .format = u"HH:mm"},
    TickStep{.ms = 15 * minute_ms, .months = 0, .format = u"HH:mm"},
    TickStep{.ms = 30 * minute_ms, .months = 0, .format = u"HH:mm"},
    TickStep{.ms = hour_ms, .months = 0, .format = u"HH:mm"},
    TickStep{.ms = 3 * hour_ms, .months = 0, .format = u"HH:mm"},
    TickStep{.ms = 6 * hour_ms, .months = 0, .format = u"HH:mm"},
    TickStep{.ms = 12 * hour_ms, .months = 0, .format = u"MMM d HH:mm"},
    TickStep{.ms = day_ms, .months = 0, .format = date_format},
    TickStep{.ms = 2 * day_ms, .months = 0, .format = date_format},
    TickStep{.ms = 7 * day_ms, .months = 0, .format = date_format},
    TickStep{.ms = 14 * day_ms, .months = 0, .format = date_format},
    TickStep{.ms = 0, .months = 1, .format = u"MMM yyyy"},
    TickStep{.ms = 0, .months = 3, .format = u"MMM yyyy"},
    TickStep{.ms = 0, .months = 6, .format = u"MMM yyyy"},
    TickStep{.ms = 0, .months = 12, .format = u"yyyy"},
};

// The smallest step whose ticks are at least min_tick_spacing_px apart.
[[nodiscard]] const TickStep& pick_step(double ms_per_px) {
  for (const TickStep& step : tick_steps) {
    const double span = step.months > 0 ? step.months * average_month_ms
                                        : static_cast<double>(step.ms);
    if (span / ms_per_px >= min_tick_spacing_px) {
      return step;
    }
  }
  return tick_steps.back();
}

}  // namespace

std::vector<TimeTick> ChartData::compute_ticks() const {
  std::vector<TimeTick> ticks;
  const double first_ms = view_.first_ms;
  const double last_ms = view_.last_ms;
  if (not(last_ms > first_ms) or not(plot_width_ > 0.0)) {
    return ticks;
  }
  const double ms_per_px = (last_ms - first_ms) / plot_width_;
  const TickStep& step = pick_step(ms_per_px);
  // Ticks are at least min_tick_spacing_px apart; the bound keeps a
  // malformed zone or date from looping on.
  const auto most = static_cast<std::size_t>(plot_width_ / 30.0) + 4;
  const QTime midnight{0, 0};
  const auto add = [&](const QDateTime& at) {
    const auto ms = static_cast<double>(at.toMSecsSinceEpoch());
    if (ms < first_ms or ms > last_ms) {
      return;
    }
    // Below half a day, the tick at midnight carries the date.
    const bool dated =
        step.ms > 0 and step.ms < 12 * hour_ms and at.time() == midnight;
    ticks.push_back(TimeTick{.position = (ms - first_ms) / ms_per_px,
                             .label = at.toString(dated ? date_format
                                                        : step.format)});
  };
  const auto end = static_cast<qint64>(last_ms);
  const QDate start =
      QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(first_ms), zone_)
          .date();
  const auto midnight_of = [&](QDate day) {
    return QDateTime{day, midnight, zone_};
  };
  if (step.months > 0) {
    const int month = (start.month() - 1) / step.months * step.months + 1;
    for (QDate day{start.year(), month, 1};
         day.isValid() and ticks.size() < most and
         midnight_of(day).toMSecsSinceEpoch() <= end;
         day = day.addMonths(step.months)) {
      add(midnight_of(day));
    }
  } else if (step.ms >= day_ms) {
    const auto days = step.ms / day_ms;
    for (QDate day = start.addDays(-(start.toJulianDay() % days));
         day.isValid() and ticks.size() < most and
         midnight_of(day).toMSecsSinceEpoch() <= end;
         day = day.addDays(days)) {
      add(midnight_of(day));
    }
  } else {
    // From each local midnight, so ticks fall on round local times on DST
    // days too.
    for (QDate day = start; day.isValid() and ticks.size() < most and
                            midnight_of(day).toMSecsSinceEpoch() <= end;
         day = day.addDays(1)) {
      const qint64 next = midnight_of(day.addDays(1)).toMSecsSinceEpoch();
      for (qint64 ms = midnight_of(day).toMSecsSinceEpoch();
           ms < next and ticks.size() < most; ms += step.ms) {
        add(QDateTime::fromMSecsSinceEpoch(ms, zone_));
      }
    }
  }
  return ticks;
}

// ---- ChartData
// -----------------------------------------------------------------

ChartData::ChartData(QObject* parent)
    : QObject{parent},
      zone_{QByteArray{display_zone.data(),
                       static_cast<qsizetype>(display_zone.size())}} {}

int ChartData::seriesCount() const { return static_cast<int>(series_.size()); }

void ChartData::set_series(std::vector<Series> series, TimeWindow full) {
  clear_lines();
  series_ = std::move(series);
  full_ = full;
  Q_EMIT dataChanged();
}

void ChartData::set_parts(Parts parts) {
  if (parts_ == parts) {
    return;
  }
  parts_ = parts;
  if (not linesVisible()) {
    clear_lines();
  }
  if (not overlaysVisible()) {
    ticks_.set({});
  }
  Q_EMIT partsChanged();
}

void ChartData::set_columns(Columns columns) { columns_ = columns; }

void ChartData::set_view(TimeWindow view, std::optional<double> hover) {
  view_.first_ms = view.first_ms;
  view_.last_ms = view.last_ms;
  view_.hovering = hover.has_value();
  view_.hover_fraction = hover.value_or(0.0);
  refill();
  update_ticks();
  Q_EMIT viewChanged();
}

ChartCosts ChartData::take_costs() {
  ChartCosts costs = std::exchange(costs_, {});
  costs.lines_drawn = lines_drawn_;
  return costs;
}

void ChartData::setPlot(double width_px, double device_pixel_ratio) {
  if (width_px == plot_width_ and device_pixel_ratio == device_pixel_ratio_) {
    return;
  }
  plot_width_ = width_px;
  device_pixel_ratio_ = device_pixel_ratio > 0.0 ? device_pixel_ratio : 1.0;
  refill();
  update_ticks();
}

void ChartData::adopt(int index, QXYSeries* line) {
  if (line == nullptr or index < 0 or
      std::cmp_greater_equal(index, pools_.size())) {
    return;
  }
  pools_.at(static_cast<std::size_t>(index))
      .push_back(PooledLine{.line = line, .filled = false});
}

void ChartData::fillOverview(QXYSeries* line, double width_px) const {
  if (line == nullptr) {
    return;
  }
  const auto columns = static_cast<std::size_t>(std::ceil(width_px));
  if (series_.empty() or columns == 0) {
    line->clear();
    return;
  }
  const Decimated decimated = m4_decimate(series_.front(), full_, columns);
  QList<QPointF> points;
  points.reserve(static_cast<qsizetype>(decimated.points.size()));
  for (const Point& p : decimated.points) {
    points.emplace_back(p.time_ms, p.value);
  }
  line->replace(points);
}

void ChartData::moveView(double first_ms, double last_ms) {
  constexpr double min_span_ms = 30.0 * 60'000.0;
  const double extent = full_.last_ms - full_.first_ms;
  const double span = std::max(min_span_ms, std::min(last_ms - first_ms, extent));
  const double start =
      std::max(full_.first_ms, std::min(first_ms, full_.last_ms - span));
  set_view({.first_ms = start, .last_ms = start + span},
           view_.hovering ? std::optional{view_.hover_fraction}
                          : std::nullopt);
}

void ChartData::setHover(bool hovering, double fraction) {
  set_view({.first_ms = view_.first_ms, .last_ms = view_.last_ms},
           hovering ? std::optional{fraction} : std::nullopt);
}

void ChartData::refill() {
  if (not linesVisible() or not(plot_width_ > 0.0)) {
    return;
  }
  const auto start = std::chrono::steady_clock::now();
  const double pixels = columns_ == Columns::device
                            ? plot_width_ * device_pixel_ratio_
                            : plot_width_;
  columns_used_ = static_cast<std::size_t>(std::ceil(pixels));
  lines_drawn_ = 0;
  for (std::size_t k = 0; k < series_.size(); ++k) {
    refill_series(k, columns_used_);
  }
  costs_.refill += std::chrono::steady_clock::now() - start;
}

void ChartData::refill_series(std::size_t index, std::size_t columns) {
  const Decimated decimated = m4_decimate(
      series_[index], {.first_ms = view_.first_ms, .last_ms = view_.last_ms},
      columns);
  std::vector<PooledLine>& pool = pools_.at(index);
  const std::size_t runs = decimated.run_ends.size();
  if (pool.size() < runs) {
    Q_EMIT linesNeeded(static_cast<int>(index),
                       static_cast<int>(runs - pool.size()));
  }
  const std::span points{decimated.points};
  const std::size_t drawn = std::min(runs, pool.size());
  std::size_t begin = 0;
  for (std::size_t r = 0; r < pool.size(); ++r) {
    PooledLine& pooled = pool[r];
    const std::size_t end = r < drawn ? decimated.run_ends[r] : begin;
    const std::span run = points.subspan(begin, end - begin);
    begin = end;
    if (pooled.line.isNull()) {
      continue;  // QML deleted it: that run is not drawn
    }
    if (r < drawn) {
      QList<QPointF> line;
      line.reserve(static_cast<qsizetype>(run.size()));
      for (const Point& p : run) {
        line.emplace_back(p.time_ms, p.value);
      }
      pooled.line->replace(line);
      pooled.filled = true;
    } else if (pooled.filled) {
      pooled.line->clear();
      pooled.filled = false;
    }
  }
  lines_drawn_ += drawn;
}

void ChartData::update_ticks() {
  if (not overlaysVisible()) {
    return;
  }
  const auto start = std::chrono::steady_clock::now();
  ticks_.set(compute_ticks());
  costs_.ticks += std::chrono::steady_clock::now() - start;
}

void ChartData::clear_lines() {
  lines_drawn_ = 0;
  for (std::vector<PooledLine>& pool : pools_) {
    for (PooledLine& pooled : pool) {
      if (pooled.filled and not pooled.line.isNull()) {
        pooled.line->clear();
      }
      pooled.filled = false;
    }
  }
}

}  // namespace mov::bench
