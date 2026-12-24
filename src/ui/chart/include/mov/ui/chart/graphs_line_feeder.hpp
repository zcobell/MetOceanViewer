// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QColor>
#include <QList>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QQmlParserStatus>
#include <QQuickItem>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "mov/app/chart_models.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/ui/chart/line_geometry.hpp"

QT_BEGIN_NAMESPACE
class QLineSeries;
QT_END_NAMESPACE

namespace mov::ui {

/// How a LineLayer draws its series, from Tokens. QML writes one as
/// `({lineWidth: ..., seriesColors: ..., ...})`.
struct LineStyle {
  Q_GADGET
  /// The observed series' width in logical px, and the others'.
  Q_PROPERTY(double lineWidth MEMBER line_width FINAL)
  Q_PROPERTY(double secondaryLineWidth MEMBER secondary_line_width FINAL)
  /// The predicted series' dashes and gaps, in line widths.
  Q_PROPERTY(QList<double> predictedDash MEMBER predicted_dash FINAL)
  /// What app::PaneSeries::swatch indexes: slotColors for a series with a
  /// letter, else seriesColors.
  Q_PROPERTY(QList<QColor> seriesColors MEMBER series_colors FINAL)
  Q_PROPERTY(QList<QColor> slotColors MEMBER slot_colors FINAL)

 public:
  double line_width = 1.0;
  double secondary_line_width = 1.0;
  QList<double> predicted_dash;
  QList<QColor> series_colors;
  QList<QColor> slot_colors;

  friend bool operator==(const LineStyle&, const LineStyle&) = default;
};

/// The samples no line shows (app::ChartSurface::markers) of every series in a
/// pane, for LineLayer's Repeater. Rows change in place, so a pan makes and
/// deletes no more items than samples come and go.
class LineMarkerListModel : public app::ChartListModel {
  Q_OBJECT

 public:
  enum Role : int {
    /// The marker's place on the plot (line_geometry.hpp). QML's names are
    /// `across` and `up`: an Item has an `x` and a `y` of its own.
    AcrossRole = first_role,
    UpRole,
    InkRole,
  };

  explicit LineMarkerListModel(QObject* parent = nullptr);
  ~LineMarkerListModel() override;
};

/// What a feeder did since the last take_costs, for the tests and the chart
/// benchmark.
struct FeedCosts {
  /// Frames read from the surface.
  std::uint32_t frames = 0;
  // Calls into Qt Graphs. A frame like the one before makes none.
  /// Lines made and added to the view.
  std::uint32_t made = 0;
  /// Lines given new points, and lines emptied.
  std::uint32_t filled = 0;
  std::uint32_t emptied = 0;
  /// Lines given another color, width or dash.
  std::uint32_t restyled = 0;

  [[nodiscard]] std::uint32_t graphs_calls() const noexcept {
    return made + filled + emptied + restyled;
  }
};

/// Puts the lines of one pane of an app::ChartSurface into a Qt Graphs
/// GraphsView (docs/chart-design.md §3.2, K6). LineLayer.qml's inside; nothing
/// else uses it.
///
/// **Axes.** The view's two axes run from 0 to 1. The feeder gives it places
/// (line_geometry.hpp), not times and values, so the lines are where the
/// view-model's own mapping puts them and Qt Graphs needs neither a time axis
/// nor a new range per frame. Lines far outside the window are cut to it.
///
/// **One pool of lines.** A LineSeries is one unbroken line, so a series with
/// gaps takes several. The pane's lines, series after series, fill lines 0 to
/// n - 1 of one pool, which grows as needed, is reused, and shrinks never (at
/// most 256 a series, K2). The rest of the pool is empty. The order matters:
/// Qt Graphs 6.11 hands out its shape paths by counting the lines that have
/// points. An empty line before a filled one shifts the count, and the last
/// path keeps drawing what it had, a ghost ("An emptied line leaves a ghost",
/// test_graphs_facts.cpp). It also sorts the lines by zValue on every polish,
/// not stably, so each line has its own.
///
/// **Work.** A frame gives Qt Graphs only the lines that differ from the last
/// one's (take_costs). A new style changes colors, widths and dashes and
/// touches no point.
///
/// **Ownership.** The lines are children of the view: one without a parent
/// would be JavaScript's to collect (P2), and the view removes its lines before
/// it goes.
///
/// GUI thread, all of it: Qt Graphs turns the points into shapes in the
/// view's polish, before the render thread sees anything. Registered for QML by
/// ui as `GraphsLineFeeder`; not final, since that derives from it.
class GraphsLineFeeder : public QObject, public QQmlParserStatus {
  Q_OBJECT
  Q_INTERFACES(QQmlParserStatus)
  Q_PROPERTY(mov::app::ChartSurface* surface READ surface WRITE setSurface
                 NOTIFY surfaceChanged FINAL)
  /// A row of the surface's panes, or overview_pane for its overview. A row
  /// that is not there has no lines.
  Q_PROPERTY(int pane READ pane WRITE setPane NOTIFY paneChanged FINAL)
  /// The GraphsView.
  Q_PROPERTY(QQuickItem* view READ view WRITE setView NOTIFY viewChanged FINAL)
  Q_PROPERTY(mov::ui::LineStyle style READ style WRITE setStyle NOTIFY
                 styleChanged FINAL)
  /// The lines on screen.
  Q_PROPERTY(int drawnLines READ drawnLines NOTIFY drawnLinesChanged FINAL)
  Q_PROPERTY(mov::ui::LineMarkerListModel* markers READ markers CONSTANT FINAL)

 public:
  static constexpr int overview_pane = -1;

  explicit GraphsLineFeeder(QObject* parent = nullptr);
  GraphsLineFeeder(const GraphsLineFeeder&) = delete;
  GraphsLineFeeder& operator=(const GraphsLineFeeder&) = delete;
  GraphsLineFeeder(GraphsLineFeeder&&) = delete;
  GraphsLineFeeder& operator=(GraphsLineFeeder&&) = delete;
  ~GraphsLineFeeder() override;

  [[nodiscard]] app::ChartSurface* surface() const { return surface_; }
  void setSurface(app::ChartSurface* surface);
  [[nodiscard]] int pane() const noexcept { return pane_; }
  void setPane(int pane);
  [[nodiscard]] QQuickItem* view() const { return view_; }
  void setView(QQuickItem* view);
  [[nodiscard]] const LineStyle& style() const noexcept { return style_; }
  void setStyle(const LineStyle& style);
  [[nodiscard]] int drawnLines() const noexcept {
    return static_cast<int>(drawn_);
  }
  [[nodiscard]] LineMarkerListModel* markers() noexcept { return &markers_; }

  [[nodiscard]] FeedCosts take_costs() noexcept;

  void classBegin() override {}
  /// The first feed: every property is set by then.
  void componentComplete() override;

 Q_SIGNALS:
  void surfaceChanged();
  void paneChanged();
  void viewChanged();
  void styleChanged();
  void drawnLinesChanged();

 private:
  struct Pen {
    QColor color;
    double width = 0.0;
    /// Empty for a solid line.
    QList<double> dash;
    friend bool operator==(const Pen&, const Pen&) = default;
  };
  /// An unbroken line of a series, as places on the plot.
  struct Line {
    app::PaneSeries series;
    QList<QPointF> places;
  };
  struct Marker {
    app::PaneSeries series;
    QPointF place;
  };
  /// A line of the pool, and what Qt Graphs was last told of it.
  struct Pooled {
    QPointer<QLineSeries> line;
    app::PaneSeries series;
    QList<QPointF> places;
    std::optional<Pen> pen;
  };
  /// What the surface shows in this pane.
  struct Frame {
    std::vector<Line> lines;
    std::vector<Marker> markers;
  };

  /// The pane's axes and its series. A pane that is not there has no series,
  /// and its axes mean nothing.
  [[nodiscard]] PlotAxes axes(app::ChartSurface& surface) const;
  [[nodiscard]] QList<app::PaneSeries> series(app::ChartSurface& surface) const;
  [[nodiscard]] Frame read_frame() const;
  [[nodiscard]] QColor color_of(const app::PaneSeries& series) const;
  [[nodiscard]] Pen pen_of(const app::PaneSeries& series) const;

  /// The surface's frame into the view, once this object is complete.
  void feed();
  void show_lines(std::vector<Line> lines);
  void show_markers();
  [[nodiscard]] Pooled make_line(int position);
  /// Gives a line its series' pen, if it has another.
  void ink(Pooled& pooled);

  QPointer<app::ChartSurface> surface_;
  int pane_ = 0;
  QPointer<QQuickItem> view_;
  LineStyle style_;
  bool complete_ = false;

  std::vector<Pooled> pool_;
  /// Lines [0, drawn_) of the pool have points; the others have none.
  std::size_t drawn_ = 0;
  std::vector<Marker> shown_markers_;
  LineMarkerListModel markers_;
  FeedCosts costs_;
};

}  // namespace mov::ui
