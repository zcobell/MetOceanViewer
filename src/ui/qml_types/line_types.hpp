// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The QML names of the line renderer's types (src/ui/chart/, mov_ui_chart),
// as map_types.hpp gives the map glue's. LineLayer.qml alone uses the feeder
// and its lists.

#include <QtQmlIntegration/qqmlintegration.h>

#include <QObject>

#include "mov/ui/chart/line_feeder.hpp"
#include "mov/ui/chart/mark_discs.hpp"

namespace mov::ui::qml {

struct LineFeederForeign {
  Q_GADGET
  QML_FOREIGN(mov::ui::LineFeeder)
  QML_NAMED_ELEMENT(LineFeeder)
};

/// LineFeeder's `lines` and `markers`.
struct LineListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::ui::LineListModel)
  QML_NAMED_ELEMENT(LineListModel)
  QML_UNCREATABLE("Created by its feeder")
};
struct LineMarkerListModelForeign {
  Q_GADGET
  QML_FOREIGN(mov::ui::LineMarkerListModel)
  QML_NAMED_ELEMENT(LineMarkerListModel)
  QML_UNCREATABLE("Created by its feeder")
};

/// The discs of a scatter plot; ScatterPlot.qml alone uses it.
struct MarkDiscsForeign {
  Q_GADGET
  QML_FOREIGN(mov::ui::MarkDiscs)
  QML_NAMED_ELEMENT(MarkDiscs)
};

}  // namespace mov::ui::qml
