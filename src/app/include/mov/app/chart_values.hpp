// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QObject>
#include <QString>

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
  /// The plot area's width, the same for every pane (LineLayer.plotArea).
  Q_PROPERTY(double widthPx MEMBER width_px FINAL)
  Q_PROPERTY(double devicePixelRatio MEMBER device_pixel_ratio FINAL)
  /// Each pane's plot height, top to bottom. A pane past its end has none
  /// yet, and no value ticks.
  Q_PROPERTY(QList<double> paneHeightsPx MEMBER pane_heights_px FINAL)
  /// The least distance between two time labels, and between two value
  /// labels: the extent of the widest label there can be, plus a gap. In time
  /// that is a repeated hour's, "01:00 CDT".
  Q_PROPERTY(double minTickSpacingPx MEMBER min_tick_spacing_px FINAL)
  Q_PROPERTY(double minValueSpacingPx MEMBER min_value_spacing_px FINAL)
  /// What the first pane keeps free of lines at its top (K23): under the
  /// zoom pill while zoomed, else under the "Now" label while now is in the
  /// window. 0 where these stand elsewhere (the expanded chart).
  Q_PROPERTY(double zoomPillPx MEMBER zoom_pill_px FINAL)
  Q_PROPERTY(double nowLabelPx MEMBER now_label_px FINAL)
  /// The overview strip's width; 0 for a surface without one.
  Q_PROPERTY(double overviewWidthPx MEMBER overview_width_px FINAL)

 public:
  double width_px = 0.0;
  double device_pixel_ratio = 1.0;
  QList<double> pane_heights_px;
  double min_tick_spacing_px = 0.0;
  double min_value_spacing_px = 0.0;
  double zoom_pill_px = 0.0;
  double now_label_px = 0.0;
  double overview_width_px = 0.0;

  friend bool operator==(const SurfaceGeometry&,
                         const SurfaceGeometry&) = default;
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
  /// It was moved from the keyboard: Escape clears it, and a change of
  /// `description` while it is keyed is announced. Not every change of the
  /// cursor: a pan moves `x` alone.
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
  Q_GADGET
  Q_PROPERTY(double minValue MEMBER min_value FINAL)
  Q_PROPERTY(double maxValue MEMBER max_value FINAL)

 public:
  double min_value = 0.0;
  double max_value = 1.0;

  friend bool operator==(const OverviewAxis&, const OverviewAxis&) = default;
};

/// One series drawn in a pane, for the pane's LineLayer.
struct PaneSeries {
  Q_GADGET
  /// Its index in the content: what ChartSurface::lines takes.
  Q_PROPERTY(int index MEMBER index FINAL)
  /// Its color: in Tokens.compareSlots when it has a letter, else in
  /// Tokens.seriesColors. The lines, the card and the legend all choose so:
  /// C17 gives Tokens one function for it.
  Q_PROPERTY(int swatch MEMBER swatch FINAL)
  /// Its station's letter in compare, else empty.
  Q_PROPERTY(QString letter MEMBER letter FINAL)
  /// The observed series, drawn wider than the others.
  Q_PROPERTY(bool observed MEMBER observed FINAL)
  /// The predicted series, drawn dashed.
  Q_PROPERTY(bool predicted MEMBER predicted FINAL)

 public:
  int index = 0;
  int swatch = 0;
  QString letter;
  bool observed = false;
  bool predicted = false;

  friend bool operator==(const PaneSeries&, const PaneSeries&) = default;
};

}  // namespace mov::app
