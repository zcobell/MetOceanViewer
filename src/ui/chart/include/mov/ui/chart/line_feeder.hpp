// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QQmlParserStatus>
#include <cstdint>

#include "mov/app/chart_models.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/ui/chart/line_geometry.hpp"

namespace mov::ui {

/// The lines of every series in a pane, for LineLayer's Repeater: one row per
/// series that has any, in the order they are drawn.
class LineListModel : public app::ChartListModel {
  Q_OBJECT

 public:
  enum Role : int {
    /// The series' unbroken lines, as places on the plot (line_geometry.hpp):
    /// a QList<QList<QPointF>>, what PathMultiline takes. A gap is between two
    /// of them.
    PolylinesRole = first_role,
    /// An app::ChartColor. QML's name is `seriesColor`.
    ColorRole,
    /// As in app::PaneSeries.
    ObservedRole,
    /// As in app::SeriesLines.
    DashedRole,
    /// As in app::PaneSeries.
    DebutRole,
  };

  explicit LineListModel(QObject* parent = nullptr);
  ~LineListModel() override;
};

/// The markers (app::SeriesLines) of every series in a pane, for LineLayer's
/// other Repeater.
class LineMarkerListModel : public app::ChartListModel {
  Q_OBJECT

 public:
  enum Role : int {
    /// The marker's place on the plot (line_geometry.hpp). QML's names are
    /// `across` and `up`: an Item has an `x` and a `y` of its own.
    AcrossRole = first_role,
    UpRole,
    /// An app::ChartColor. QML's name is `seriesColor`.
    ColorRole,
    /// As in app::PaneSeries.
    DebutRole,
  };

  explicit LineMarkerListModel(QObject* parent = nullptr);
  ~LineMarkerListModel() override;
};

/// Reads the lines and markers of one pane of an app::ChartSurface into two
/// list models, on each frame that has new ones (docs/chart-design.md §3.2,
/// K6). LineLayer.qml's inside; nothing else uses it.
///
/// It gives places on the plot (line_geometry.hpp), not times and values, so
/// the lines are where the view-model's own mapping puts them, whatever the
/// plot's size. Lines far outside the window are cut to it. Rows change in
/// place and only where they differ, so a pan makes and deletes no items, and
/// a frame with the same lines costs the comparison.
///
/// GUI thread. Registered for QML by ui as `LineFeeder`; not final, since that
/// derives from it.
class LineFeeder : public QObject, public QQmlParserStatus {
  Q_OBJECT
  Q_INTERFACES(QQmlParserStatus)
  Q_PROPERTY(mov::app::ChartSurface* surface READ surface WRITE setSurface
                 NOTIFY surfaceChanged FINAL)
  /// A row of the surface's panes. A row that is not there has no lines: -1 is
  /// what a delegate has on its way out.
  Q_PROPERTY(int pane READ pane WRITE setPane NOTIFY paneChanged FINAL)
  /// Read the surface's overview, not a pane.
  Q_PROPERTY(bool overview READ overview WRITE setOverview NOTIFY
                 overviewChanged FINAL)
  Q_PROPERTY(mov::ui::LineListModel* lines READ lines CONSTANT FINAL)
  Q_PROPERTY(mov::ui::LineMarkerListModel* markers READ markers CONSTANT FINAL)
  /// The unbroken lines of all of `lines`.
  Q_PROPERTY(int lineCount READ lineCount NOTIFY lineCountChanged FINAL)

 public:
  explicit LineFeeder(QObject* parent = nullptr);
  LineFeeder(const LineFeeder&) = delete;
  LineFeeder& operator=(const LineFeeder&) = delete;
  LineFeeder(LineFeeder&&) = delete;
  LineFeeder& operator=(LineFeeder&&) = delete;
  ~LineFeeder() override;

  [[nodiscard]] app::ChartSurface* surface() const { return surface_; }
  void setSurface(app::ChartSurface* surface);
  [[nodiscard]] int pane() const noexcept { return pane_; }
  void setPane(int pane);
  [[nodiscard]] bool overview() const noexcept { return overview_; }
  void setOverview(bool overview);
  [[nodiscard]] LineListModel* lines() noexcept { return &lines_; }
  [[nodiscard]] LineMarkerListModel* markers() noexcept { return &markers_; }
  [[nodiscard]] int lineCount() const noexcept { return line_count_; }

  /// Frames read from the surface so far, for the tests.
  [[nodiscard]] std::uint32_t frames_read() const noexcept { return frames_; }

  void classBegin() override {}
  /// The first feed: every property is set by then.
  void componentComplete() override;

 Q_SIGNALS:
  void surfaceChanged();
  void paneChanged();
  void overviewChanged();
  void lineCountChanged();

 private:
  /// The surface's frame into the models, once this object is complete.
  void feed();

  QPointer<app::ChartSurface> surface_;
  int pane_ = -1;
  bool overview_ = false;
  bool complete_ = false;
  LineListModel lines_;
  LineMarkerListModel markers_;
  int line_count_ = 0;
  std::uint32_t frames_ = 0;
};

}  // namespace mov::ui
