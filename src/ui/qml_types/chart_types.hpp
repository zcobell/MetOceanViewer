// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The QML names of the chart's types (docs/chart-design.md §6.1), as
// app_types.hpp gives the other view-models': foreign declarations compiled
// into the MetOceanViewer module, the types found in mov_app's metatypes.
// tests/ui/qml/ChartTypesProbe.qml uses each.

#include <QtQmlIntegration/qqmlintegration.h>

#include <QObject>

#include "mov/app/chart.hpp"
#include "mov/app/chart_color.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_table_model.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/view/line_style.hpp"

namespace mov::ui::qml {

/// The content, the visibility and the window that two surfaces draw.
struct ChartForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::Chart)
  QML_NAMED_ELEMENT(Chart)
  QML_UNCREATABLE("Created by its view-model")
};

/// One drawing of a chart (Chart::panel, Chart::expanded).
struct ChartSurfaceForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::ChartSurface)
  QML_NAMED_ELEMENT(ChartSurface)
  QML_UNCREATABLE("Created by its chart")
};

/// The time axis' ticks (ChartSurface::ticks).
struct TimeTickListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::TimeTickListModel)
  QML_NAMED_ELEMENT(TimeTickListModel)
  QML_UNCREATABLE("Created by its surface")
};

/// The panes, top to bottom (ChartSurface::panes).
struct PaneListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::PaneListModel)
  QML_NAMED_ELEMENT(PaneListModel)
  QML_UNCREATABLE("Created by its surface")
};

/// The stations' letters at the lines' ends (ChartSurface::letters).
struct LetterListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::LetterListModel)
  QML_NAMED_ELEMENT(LetterListModel)
  QML_UNCREATABLE("Created by its surface")
};

/// One pane's value ticks (PaneListModel's `valueTicks`).
struct ValueTickListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::ValueTickListModel)
  QML_NAMED_ELEMENT(ValueTickListModel)
  QML_UNCREATABLE("Created by its surface")
};

/// The series' values at the crosshair (ChartSurface::readout). QML names a
/// row's `valueState` `ReadoutListModel.Missing` and so on.
struct ReadoutListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::ReadoutListModel)
  QML_NAMED_ELEMENT(ReadoutListModel)
  QML_UNCREATABLE("Created by its surface")
};

/// The window's samples as rows, made by the table that shows them
/// (ChartTable.qml).
struct ChartTableModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::ChartTableModel)
  QML_NAMED_ELEMENT(ChartTableModel)
};
struct ChartTableColumnForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::ChartTableColumn)
  QML_VALUE_TYPE(chartTableColumn)
};
struct ChartTableCellForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::ChartTableCell)
  QML_VALUE_TYPE(chartTableCell)
};

/// What QML measures for a surface (ChartSurface::setGeometry), written as a
/// JavaScript object.
struct SurfaceGeometryForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::SurfaceGeometry)
  QML_VALUE_TYPE(surfaceGeometry)
  QML_STRUCTURED_VALUE
};

/// How large the time labels are drawn (ChartSurface::placeTimeLabels),
/// likewise.
struct TimeLabelSizesForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::TimeLabelSizes)
  QML_VALUE_TYPE(timeLabelSizes)
  QML_STRUCTURED_VALUE
};

/// Whose color a series has, from its model's row to Tokens.seriesColor, which
/// has the color.
struct ChartColorForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::ChartColor)
  QML_VALUE_TYPE(chartColor)
};

// The parts of a frame. QML reads them, never makes one.

struct TimeLabelSamplesForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::TimeLabelSamples)
  QML_VALUE_TYPE(timeLabelSamples)
};

struct TimeLabelPlaceForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::TimeLabelPlace)
  QML_VALUE_TYPE(timeLabelPlace)
};

struct TimeLabelPlacesForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::TimeLabelPlaces)
  QML_VALUE_TYPE(timeLabelPlaces)
};

struct ChartWindowForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::ChartWindow)
  QML_VALUE_TYPE(chartWindow)
};

struct ChartCursorForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::ChartCursor)
  QML_VALUE_TYPE(chartCursor)
};

struct NowMarkForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::NowMark)
  QML_VALUE_TYPE(nowMark)
};

struct OverviewDateForeign {
  Q_GADGET
  QML_FOREIGN(mov::app::OverviewDate)
  QML_VALUE_TYPE(overviewDate)
};

/// What a line is stroked with (the models' `linePattern`):
/// `LinePattern.Solid`, `LinePattern.ShortDashes` and so on. view has no Qt, so
/// view::LinePattern is named again here.
namespace line_pattern_names {
Q_NAMESPACE
QML_NAMED_ELEMENT(LinePattern)
enum class Value : int {
  Solid = static_cast<int>(view::LinePattern::solid),
  ShortDashes = static_cast<int>(view::LinePattern::short_dashes),
  LongDashes = static_cast<int>(view::LinePattern::long_dashes),
  Dotted = static_cast<int>(view::LinePattern::dotted),
};
Q_ENUM_NS(Value)
}  // namespace line_pattern_names

/// The user's choice for a project layer's lines
/// (ProjectLayerListModel::setLineStyle), as LinePattern has its own:
/// `LineStyle.Solid`, `LineStyle.LongDashes` and `LineStyle.Dotted`.
namespace line_style_names {
Q_NAMESPACE
QML_NAMED_ELEMENT(LineStyle)
enum class Value : int {
  Solid = static_cast<int>(view::LineStyle::solid),
  LongDashes = static_cast<int>(view::LineStyle::long_dashes),
  Dotted = static_cast<int>(view::LineStyle::dotted),
};
Q_ENUM_NS(Value)
}  // namespace line_style_names

}  // namespace mov::ui::qml
