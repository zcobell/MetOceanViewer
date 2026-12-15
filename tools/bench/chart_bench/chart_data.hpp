// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QtQmlIntegration/qqmlintegration.h>

#include <QList>
#include <QObject>
#include <QString>
#include <QTimeZone>
#include <QtGraphs/QXYSeries>
#include <chrono>
#include <vector>

#include "m4.hpp"

namespace mov::bench {

/// A time tick of the chart's own time axis: its x in plot-area pixels and
/// its label in the display time zone.
class TimeTick {
  Q_GADGET
  QML_VALUE_TYPE(timeTick)
  Q_PROPERTY(double position MEMBER position FINAL)
  Q_PROPERTY(QString label MEMBER label FINAL)
 public:
  double position = 0.0;
  QString label;
};

/// The benchmark's series, and what QML needs to draw them with Qt Graphs:
/// a decimated refill of a LineSeries and the time ticks. GUI thread only.
class ChartData : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("Created by the benchmark")
  Q_PROPERTY(double firstMs READ firstMs NOTIFY changed FINAL)
  Q_PROPERTY(double lastMs READ lastMs NOTIFY changed FINAL)
  Q_PROPERTY(int seriesCount READ seriesCount NOTIFY changed FINAL)

 public:
  using QObject::QObject;

  /// Replaces the series; `full` spans all of them.
  void set_series(std::vector<Series> series, TimeWindow full);

  [[nodiscard]] TimeWindow full() const { return full_; }

  /// The time spent in fill() since the last call, and resets it.
  [[nodiscard]] std::chrono::nanoseconds take_fill_time();

  [[nodiscard]] double firstMs() const { return full_.first_ms; }
  [[nodiscard]] double lastMs() const { return full_.last_ms; }
  [[nodiscard]] int seriesCount() const;

  /// Refills `line` with series `index` decimated (m4_decimate) over
  /// [first_ms, last_ms] at `columns` pixel columns, or clears it if there is
  /// no such series. Qt Graphs has no line breaks, so a gap is drawn across.
  Q_INVOKABLE void fill(QXYSeries* line, int index, double first_ms,
                        double last_ms, int columns);

  /// Ticks on calendar boundaries of the display zone (America/Chicago, so
  /// the zone conversion is part of the cost), at least 90 px apart.
  Q_INVOKABLE QList<mov::bench::TimeTick> timeTicks(double first_ms,
                                                    double last_ms,
                                                    double width_px) const;

 Q_SIGNALS:
  void changed();

 private:
  std::vector<Series> series_;
  TimeWindow full_{.first_ms = 0.0, .last_ms = 1.0};
  std::chrono::nanoseconds fill_time_{};
  QTimeZone zone_{QByteArrayLiteral("America/Chicago")};
};

}  // namespace mov::bench
