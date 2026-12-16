// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QtQmlIntegration/qqmlintegration.h>

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimeZone>
#include <QVariant>
#include <QtGraphs/QXYSeries>
#include <array>
#include <chrono>
#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

#include "bench_core.hpp"
#include "m4.hpp"

namespace mov::bench {

/// What the chart shows, published as one value so that QML's bindings on it
/// run once per frame: the visible time range and the crosshair.
class ChartView {
  Q_GADGET
  QML_VALUE_TYPE(chartView)
  Q_PROPERTY(double firstMs MEMBER first_ms FINAL)
  Q_PROPERTY(double lastMs MEMBER last_ms FINAL)
  Q_PROPERTY(bool hovering MEMBER hovering FINAL)
  /// The crosshair's x as a fraction of the plot width (when hovering).
  Q_PROPERTY(double hoverFraction MEMBER hover_fraction FINAL)
 public:
  double first_ms = 0.0;
  double last_ms = 1.0;
  bool hovering = false;
  double hover_fraction = 0.0;
};

/// A time tick: its x in plot-area pixels and its label.
struct TimeTick {
  double position;
  QString label;
};

/// The time ticks as a list model updated in place, so the chart's tick
/// delegates stay and only their positions and labels change.
class TickModel : public QAbstractListModel {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("Owned by ChartData")

 public:
  enum Role : int { position_role = Qt::UserRole + 1, label_role };

  using QAbstractListModel::QAbstractListModel;

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

  /// Replaces the ticks: rows are added or removed at the end only, the
  /// others change in place.
  void set(std::vector<TimeTick> ticks);

 private:
  std::vector<TimeTick> ticks_;
};

/// What the GUI thread spent on the chart since the last take_costs(), and
/// how many lines it draws.
struct ChartCosts {
  std::chrono::nanoseconds refill{};  ///< decimating and refilling the lines
  std::chrono::nanoseconds ticks{};   ///< computing the time ticks
  std::size_t lines_drawn = 0;        ///< line series with points now
};

/// The benchmark's chart model: the series, the view, the decimated refill
/// of the chart's line series and the time ticks. The chart draws each run
/// of a series (outages break a series into runs) as its own LineSeries,
/// from a pool that QML extends on linesNeeded(): Qt Graphs draws a series
/// as one QPainterPath, which a NaN does not break. GUI thread only, except
/// take_costs() (see there).
class ChartData : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("Created by the benchmark")
  Q_PROPERTY(mov::bench::ChartView view READ view NOTIFY viewChanged FINAL)
  Q_PROPERTY(mov::bench::TickModel* ticks READ ticks CONSTANT FINAL)
  Q_PROPERTY(double dataFirstMs READ dataFirstMs NOTIFY dataChanged FINAL)
  Q_PROPERTY(double dataLastMs READ dataLastMs NOTIFY dataChanged FINAL)
  Q_PROPERTY(int seriesCount READ seriesCount NOTIFY dataChanged FINAL)
  Q_PROPERTY(bool linesVisible READ linesVisible NOTIFY partsChanged FINAL)
  Q_PROPERTY(
      bool overlaysVisible READ overlaysVisible NOTIFY partsChanged FINAL)

 public:
  /// The display zone of the time ticks: a zone with daylight saving, so
  /// the conversion is part of the cost. main() checks that it exists.
  static constexpr std::string_view display_zone = "America/Chicago";

  explicit ChartData(QObject* parent = nullptr);

  /// Replaces the series; `full` spans all of them. Clears the lines.
  void set_series(std::vector<Series> series, TimeWindow full);
  void set_parts(Parts parts);
  void set_columns(Columns columns);
  /// Shows `view` (inside the data) with the crosshair at `hover` (a
  /// fraction of the plot width) or none: refills the lines, recomputes the
  /// ticks, then notifies once.
  void set_view(TimeWindow view, std::optional<double> hover);

  [[nodiscard]] TimeWindow full() const { return full_; }
  /// The decimation columns of the last refill.
  [[nodiscard]] std::size_t columns() const { return columns_used_; }

  /// The costs since the last call, and resets them. Called on the render
  /// thread in beforeSynchronizing, while the GUI thread is blocked (or on
  /// the GUI thread, with the basic render loop).
  [[nodiscard]] ChartCosts take_costs();

  [[nodiscard]] ChartView view() const { return view_; }
  [[nodiscard]] TickModel* ticks() { return &ticks_; }
  [[nodiscard]] double dataFirstMs() const { return full_.first_ms; }
  [[nodiscard]] double dataLastMs() const { return full_.last_ms; }
  [[nodiscard]] int seriesCount() const;
  [[nodiscard]] bool linesVisible() const { return parts_ != Parts::overlays; }
  [[nodiscard]] bool overlaysVisible() const { return parts_ != Parts::lines; }

  /// The plot area's width in logical pixels and the window's device pixel
  /// ratio; a change refills.
  Q_INVOKABLE void setPlot(double width_px, double device_pixel_ratio);
  /// Gives the model a line series for series `index` (on linesNeeded).
  Q_INVOKABLE void adopt(int index, QXYSeries* line);
  /// Fills the overview's line: series 0 over all the data at `width_px`
  /// columns, its runs joined (the overview draws across outages).
  Q_INVOKABLE void fillOverview(QXYSeries* line, double width_px) const;
  /// The view from the user's wheel and drag: kept inside the data, at least
  /// 30 minutes wide.
  Q_INVOKABLE void moveView(double first_ms, double last_ms);
  /// The crosshair from the user's pointer.
  Q_INVOKABLE void setHover(bool hovering, double fraction);

 Q_SIGNALS:
  void viewChanged();
  void dataChanged();
  void partsChanged();
  /// Series `index` needs `count` more line series: the handler calls
  /// adopt() for each before it returns.
  void linesNeeded(int index, int count);

 private:
  struct PooledLine {
    QPointer<QXYSeries> line;
    bool filled = false;
  };

  void refill();
  void refill_series(std::size_t index, std::size_t columns);
  void update_ticks();
  void clear_lines();
  [[nodiscard]] std::vector<TimeTick> compute_ticks() const;

  std::vector<Series> series_;
  TimeWindow full_{.first_ms = 0.0, .last_ms = 1.0};
  ChartView view_;
  Parts parts_ = Parts::all;
  Columns columns_ = Columns::device;
  double plot_width_ = 0.0;
  double device_pixel_ratio_ = 1.0;
  std::size_t columns_used_ = 0;
  std::array<std::vector<PooledLine>, max_series> pools_;
  TickModel ticks_;
  ChartCosts costs_;  // its lines_drawn unused: lines_drawn_ holds it
  std::size_t lines_drawn_ = 0;
  QTimeZone zone_;
};

}  // namespace mov::bench
