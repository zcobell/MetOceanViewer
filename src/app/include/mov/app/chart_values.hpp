// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include "mov/app/chart_color.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/time_ticks.hpp"

/// The values a ChartSurface exchanges with QML (docs/chart-design.md §6.1),
/// each registered by ui as a value type (src/ui/qml_types/chart_types.hpp).
/// Pixels are logical ones. An x counts from the plot area's left edge, a y
/// from the top of its pane's plot area.
namespace mov::app {

/// The room a surface has, as QML measures it. QML writes one as
/// `({widthPx: ..., paneHeightsPx: [140, 96], ...})`. A length left out, not
/// finite or negative is 0, which means "not laid out yet": without a width
/// a surface has panes but no lines and no ticks. Such a pixel ratio is 1.
struct SurfaceGeometry {
  Q_GADGET
  /// The plot area's width, the same for every pane: ChartView's, less the
  /// gutter that it keeps for the value labels.
  Q_PROPERTY(double widthPx MEMBER width_px FINAL)
  Q_PROPERTY(double devicePixelRatio MEMBER device_pixel_ratio FINAL)
  /// Each pane's plot height, top to bottom. A pane past its end has none
  /// yet, and no value ticks.
  Q_PROPERTY(QList<double> paneHeightsPx MEMBER pane_heights_px FINAL)
  /// The least distance between two time labels of each kind: the width of
  /// the widest of ChartSurface::tickSamples' texts of that kind, plus a gap.
  /// There are no time ticks while one of the three is 0.
  Q_PROPERTY(double timeLabelSpacingPx READ time_label_spacing_px WRITE
                 set_time_label_spacing_px FINAL)
  Q_PROPERTY(double dayLabelSpacingPx READ day_label_spacing_px WRITE
                 set_day_label_spacing_px FINAL)
  Q_PROPERTY(double monthLabelSpacingPx READ month_label_spacing_px WRITE
                 set_month_label_spacing_px FINAL)
  /// The same between two value labels: a label's height plus a gap.
  Q_PROPERTY(double minValueSpacingPx MEMBER min_value_spacing_px FINAL)
  /// What the first pane keeps free of lines at its top (K23): under the
  /// zoom pill while zoomed, and under the "Now" label while now is in the
  /// window; the larger where both are. 0 for one that stands elsewhere, as the
  /// pill does in the expanded chart.
  Q_PROPERTY(double zoomPillPx MEMBER zoom_pill_px FINAL)
  Q_PROPERTY(double nowLabelPx MEMBER now_label_px FINAL)
  /// The overview strip's width; 0 for a surface without one.
  Q_PROPERTY(double overviewWidthPx MEMBER overview_width_px FINAL)
  /// How wide the lines are drawn (view::LineWidths), in the panes and the
  /// overview: whether a line has its pattern depends on it.
  Q_PROPERTY(double observedLinePx MEMBER observed_line_px FINAL)
  Q_PROPERTY(double otherLinePx MEMBER other_line_px FINAL)

 public:
  double width_px = 0.0;
  double device_pixel_ratio = 1.0;
  QList<double> pane_heights_px;
  view::TimeLabelSpacing time_labels{};
  double min_value_spacing_px = 0.0;
  double zoom_pill_px = 0.0;
  double now_label_px = 0.0;
  double overview_width_px = 0.0;
  double observed_line_px = view::LineWidths{}.observed;
  double other_line_px = view::LineWidths{}.other;

  [[nodiscard]] view::LineWidths line_widths() const noexcept {
    return {.observed = observed_line_px, .other = other_line_px};
  }

  [[nodiscard]] double time_label_spacing_px() const noexcept {
    return time_labels.time_px;
  }
  void set_time_label_spacing_px(double px) noexcept {
    time_labels.time_px = px;
  }
  [[nodiscard]] double day_label_spacing_px() const noexcept {
    return time_labels.day_px;
  }
  void set_day_label_spacing_px(double px) noexcept { time_labels.day_px = px; }
  [[nodiscard]] double month_label_spacing_px() const noexcept {
    return time_labels.month_px;
  }
  void set_month_label_spacing_px(double px) noexcept {
    time_labels.month_px = px;
  }

  friend bool operator==(const SurfaceGeometry&,
                         const SurfaceGeometry&) = default;
};

/// Sample labels of the time axis, for whoever spaces them to measure: texts of
/// which one is as wide as any label of its kind in the chart's whole span, so
/// a pan never changes the spacing.
struct TimeLabelSamples {
  Q_GADGET
  /// "00:00", or where clocks are set back in the span each way a repeated
  /// time is told apart: "01:59 CDT", "01:00 CST". Not drawn semibold.
  Q_PROPERTY(QStringList times MEMBER times FINAL)
  /// "Jan 28" to "Dec 28". Drawn semibold, as the months are.
  Q_PROPERTY(QStringList days MEMBER days FINAL)
  /// "Jan 2000" to "Dec 2000"; a year alone is spaced as a month.
  Q_PROPERTY(QStringList months MEMBER months FINAL)

 public:
  QStringList times;
  QStringList days;
  QStringList months;

  friend bool operator==(const TimeLabelSamples&,
                         const TimeLabelSamples&) = default;
};

/// How large the time axis' labels are drawn, for whoever places them
/// (ChartSurface::placeTimeLabels). QML writes one as `({widthsPx: [...],
/// gapPx: 8, nowWidthPx: 0})`.
struct TimeLabelSizes {
  Q_GADGET
  /// One for one with ChartSurface::ticks. A label past the list's end is left
  /// out.
  Q_PROPERTY(QList<double> widthsPx MEMBER widths_px FINAL)
  /// The least room between two labels.
  Q_PROPERTY(double gapPx MEMBER gap_px FINAL)
  /// The label "Now"'s; 0 where "Now" stands elsewhere.
  Q_PROPERTY(double nowWidthPx MEMBER now_width_px FINAL)

 public:
  QList<double> widths_px;
  double gap_px = 0.0;
  double now_width_px = 0.0;

  friend bool operator==(const TimeLabelSizes&,
                         const TimeLabelSizes&) = default;
};

/// Where a time label stands (ChartSurface::placeTimeLabels).
struct TimeLabelPlace {
  Q_GADGET
  /// Whether it has a place. shiftPx means nothing if not.
  Q_PROPERTY(bool shown MEMBER shown FINAL)
  /// From its tick to its center: 0, but for a label that would leave the plot.
  Q_PROPERTY(double shiftPx MEMBER shift_px FINAL)

 public:
  bool shown = false;
  double shift_px = 0.0;

  friend bool operator==(const TimeLabelPlace&,
                         const TimeLabelPlace&) = default;
};

/// Where the time axis' labels stand in one drawing.
struct TimeLabelPlaces {
  Q_GADGET
  /// One for one with ChartSurface::ticks.
  Q_PROPERTY(QList<mov::app::TimeLabelPlace> ticks MEMBER ticks FINAL)
  /// The label "Now", counted from the line at now.
  Q_PROPERTY(mov::app::TimeLabelPlace now MEMBER now FINAL)

 public:
  QList<TimeLabelPlace> ticks;
  TimeLabelPlace now;

  friend bool operator==(const TimeLabelPlaces&,
                         const TimeLabelPlaces&) = default;
};

/// The window a surface's lines are drawn in, in milliseconds since the
/// epoch (the x of its lines), and the whole span around it.
struct ChartWindow {
  Q_GADGET
  Q_PROPERTY(double startMs MEMBER start_ms FINAL)
  Q_PROPERTY(double endMs MEMBER end_ms FINAL)
  Q_PROPERTY(double spanStartMs MEMBER span_start_ms FINAL)
  Q_PROPERTY(double spanEndMs MEMBER span_end_ms FINAL)
  /// Not zoomed: no pill.
  Q_PROPERTY(bool atFullSpan MEMBER at_full_span FINAL)
  /// The zoom pill's text, without its "Showing" (left out where there is no
  /// room): "Dec 21, 06:00 to Dec 22, 02:00".
  Q_PROPERTY(QString text MEMBER text FINAL)
  /// The same in full for the accessible name: years, times and the zone.
  Q_PROPERTY(QString fullText MEMBER full_text FINAL)

 public:
  double start_ms = 0.0;
  double end_ms = 1.0;
  double span_start_ms = 0.0;
  double span_end_ms = 1.0;
  bool at_full_span = true;
  QString text;
  QString full_text;

  friend bool operator==(const ChartWindow&, const ChartWindow&) = default;
};

/// The crosshair.
struct ChartCursor {
  Q_GADGET
  /// Whether there is one, inside the window. The rest means nothing if not.
  Q_PROPERTY(bool shown MEMBER shown FINAL)
  /// It was moved from the keyboard: Escape clears it
  /// (ChartSurface::clearKeyedCursor), and a change of `description` is
  /// announced. Not every change of the cursor: a pan moves `x` alone.
  Q_PROPERTY(bool keyed MEMBER keyed FINAL)
  Q_PROPERTY(double x MEMBER x FINAL)
  /// Its time in the zone: "Dec 21, 20:54 CST".
  Q_PROPERTY(QString timeText MEMBER time_text FINAL)
  /// The whole readout as a sentence: "Dec 21, 20:54 CST: Observed 0.589 m,
  /// Predicted 0.396 m".
  Q_PROPERTY(QString description MEMBER description FINAL)

 public:
  bool shown = false;
  bool keyed = false;
  double x = 0.0;
  QString time_text;
  QString description;

  friend bool operator==(const ChartCursor&, const ChartCursor&) = default;
};

/// The line at now (K20).
struct NowMark {
  Q_GADGET
  /// Whether now lies inside the window. x means nothing if not.
  Q_PROPERTY(bool shown MEMBER shown FINAL)
  Q_PROPERTY(double x MEMBER x FINAL)

 public:
  bool shown = false;
  double x = 0.0;

  friend bool operator==(const NowMark&, const NowMark&) = default;
};

/// The value axis of the overview's lines.
struct OverviewAxis {
  double min_value = 0.0;
  double max_value = 1.0;

  friend bool operator==(const OverviewAxis&, const OverviewAxis&) = default;
};

/// A date under the overview.
struct OverviewDate {
  Q_GADGET
  /// Pixels from the overview's left edge.
  Q_PROPERTY(double x MEMBER x FINAL)
  /// "Dec 21", "Dec 2026" or "2026".
  Q_PROPERTY(QString label MEMBER label FINAL)

 public:
  double x = 0.0;
  QString label;

  friend bool operator==(const OverviewDate&, const OverviewDate&) = default;
};

/// One series drawn in a pane, for the pane's LineLayer.
struct PaneSeries {
  /// Its index in the content.
  int index = 0;
  ChartColor color;
  /// The observed series, drawn wider than the others.
  bool observed = false;
  /// What its swatch shows, and its line while that can be seen
  /// (SeriesLines::pattern).
  view::LinePattern pattern = view::LinePattern::solid;
  /// Debut::serial, as QML has it: 0 for a line that is there at once.
  int debut = 0;

  friend bool operator==(const PaneSeries&, const PaneSeries&) = default;
};

}  // namespace mov::app
