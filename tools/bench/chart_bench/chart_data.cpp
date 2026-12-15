// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "chart_data.hpp"

#include <QDate>
#include <QDateTime>
#include <QList>
#include <QPointF>
#include <QString>
#include <QTime>
#include <QtGraphs/QXYSeries>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "m4.hpp"

namespace mov::bench {

namespace {

// A tick step: a fixed duration, or a number of calendar months.
struct TickStep {
  std::int64_t ms;
  int months;
  const char* format;
};

constexpr std::int64_t minute_ms = 60'000;
constexpr std::int64_t hour_ms = 60 * minute_ms;
constexpr std::int64_t day_ms = 24 * hour_ms;
constexpr double min_tick_spacing_px = 90.0;
constexpr double average_month_ms = 30.44 * static_cast<double>(day_ms);

constexpr std::array tick_steps{
    TickStep{.ms = minute_ms, .months = 0, .format = "HH:mm"},
    TickStep{.ms = 5 * minute_ms, .months = 0, .format = "HH:mm"},
    TickStep{.ms = 15 * minute_ms, .months = 0, .format = "HH:mm"},
    TickStep{.ms = 30 * minute_ms, .months = 0, .format = "HH:mm"},
    TickStep{.ms = hour_ms, .months = 0, .format = "HH:mm"},
    TickStep{.ms = 3 * hour_ms, .months = 0, .format = "HH:mm"},
    TickStep{.ms = 6 * hour_ms, .months = 0, .format = "HH:mm"},
    TickStep{.ms = 12 * hour_ms, .months = 0, .format = "MMM d HH:mm"},
    TickStep{.ms = day_ms, .months = 0, .format = "MMM d"},
    TickStep{.ms = 2 * day_ms, .months = 0, .format = "MMM d"},
    TickStep{.ms = 7 * day_ms, .months = 0, .format = "MMM d"},
    TickStep{.ms = 14 * day_ms, .months = 0, .format = "MMM d"},
    TickStep{.ms = 0, .months = 1, .format = "MMM yyyy"},
    TickStep{.ms = 0, .months = 3, .format = "MMM yyyy"},
    TickStep{.ms = 0, .months = 6, .format = "MMM yyyy"},
    TickStep{.ms = 0, .months = 12, .format = "yyyy"},
};

// The smallest step whose ticks are at least min_tick_spacing_px apart.
const TickStep& pick_step(double ms_per_px) {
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

void ChartData::set_series(std::vector<Series> series, TimeWindow full) {
  series_ = std::move(series);
  full_ = full;
  Q_EMIT changed();
}

std::chrono::nanoseconds ChartData::take_fill_time() {
  return std::exchange(fill_time_, std::chrono::nanoseconds{});
}

int ChartData::seriesCount() const { return static_cast<int>(series_.size()); }

void ChartData::fill(QXYSeries* line, int index, double first_ms,
                     double last_ms, int columns) {
  if (line == nullptr) {
    return;
  }
  const auto start = std::chrono::steady_clock::now();
  if (index < 0 or std::cmp_greater_equal(index, series_.size()) or
      columns <= 0) {
    line->clear();
  } else {
    const Decimated decimated =
        m4_decimate(series_[static_cast<std::size_t>(index)],
                    TimeWindow{.first_ms = first_ms, .last_ms = last_ms},
                    static_cast<std::size_t>(columns));
    QList<QPointF> points;
    points.reserve(static_cast<qsizetype>(decimated.points.size()));
    for (const Point& p : decimated.points) {
      points.emplace_back(p.time_ms, p.value);
    }
    line->replace(points);
  }
  fill_time_ += std::chrono::steady_clock::now() - start;
}

QList<TimeTick> ChartData::timeTicks(double first_ms, double last_ms,
                                     double width_px) const {
  QList<TimeTick> ticks;
  if (not(last_ms > first_ms) or not(width_px > 0.0)) {
    return ticks;
  }
  const double ms_per_px = (last_ms - first_ms) / width_px;
  const TickStep& step = pick_step(ms_per_px);
  const QTime midnight{0, 0};
  const auto add = [&](const QDateTime& at) {
    const auto ms = static_cast<double>(at.toMSecsSinceEpoch());
    if (ms < first_ms or ms > last_ms) {
      return;
    }
    // Below half a day, the tick at midnight carries the date.
    const bool dated =
        step.ms > 0 and step.ms < 12 * hour_ms and at.time() == midnight;
    ticks.append(TimeTick{
        .position = (ms - first_ms) / ms_per_px,
        .label = at.toString(dated ? QStringLiteral("MMM d")
                                   : QString::fromLatin1(step.format))});
  };
  const auto end = static_cast<qint64>(last_ms);
  const QDate start =
      QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(first_ms), zone_)
          .date();
  if (step.months > 0) {
    const int month = (start.month() - 1) / step.months * step.months + 1;
    for (QDateTime at{QDate{start.year(), month, 1}, midnight, zone_};
         at.toMSecsSinceEpoch() <= end; at = at.addMonths(step.months)) {
      add(at);
    }
  } else if (step.ms >= day_ms) {
    const auto days = step.ms / day_ms;
    for (QDate day = start.addDays(-(start.toJulianDay() % days));
         QDateTime{day, midnight, zone_}.toMSecsSinceEpoch() <= end;
         day = day.addDays(days)) {
      add(QDateTime{day, midnight, zone_});
    }
  } else {
    // From each local midnight, so ticks fall on round local times on DST
    // days too.
    for (QDate day = start;
         QDateTime{day, midnight, zone_}.toMSecsSinceEpoch() <= end;
         day = day.addDays(1)) {
      const qint64 next =
          QDateTime{day.addDays(1), midnight, zone_}.toMSecsSinceEpoch();
      for (qint64 ms = QDateTime{day, midnight, zone_}.toMSecsSinceEpoch();
           ms < next; ms += step.ms) {
        add(QDateTime::fromMSecsSinceEpoch(ms, zone_));
      }
    }
  }
  return ticks;
}

}  // namespace mov::bench
