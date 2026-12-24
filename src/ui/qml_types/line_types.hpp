// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The QML names of the line renderer's types (src/ui/chart/, mov_ui_chart),
// as map_types.hpp gives the map glue's. LineLayer.qml alone uses them.

#include <QtQmlIntegration/qqmlintegration.h>

#include <QObject>

#include "mov/ui/chart/graphs_line_feeder.hpp"

namespace mov::ui::qml {

struct GraphsLineFeederForeign {
  Q_GADGET
  QML_FOREIGN(mov::ui::GraphsLineFeeder)
  QML_NAMED_ELEMENT(GraphsLineFeeder)
};

/// GraphsLineFeeder's `style`, written as a JavaScript object.
struct LineStyleForeign {
  Q_GADGET
  QML_FOREIGN(mov::ui::LineStyle)
  QML_VALUE_TYPE(lineStyle)
  QML_STRUCTURED_VALUE
};

/// GraphsLineFeeder's `markers`.
struct LineMarkerListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::ui::LineMarkerListModel)
  QML_NAMED_ELEMENT(LineMarkerListModel)
  QML_UNCREATABLE("Created by its feeder")
};

}  // namespace mov::ui::qml
