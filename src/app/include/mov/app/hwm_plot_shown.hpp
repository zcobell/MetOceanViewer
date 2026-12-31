// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QString>

#include "mov/app/hwm_legend.hpp"
#include "mov/app/hwm_plot_keys.hpp"
#include "mov/app/hwm_plot_types.hpp"
#include "mov/app/hwm_plot_words.hpp"
#include "mov/view/hwm_plot.hpp"

namespace mov::app {

/// All that a scatter plot of high-water marks tells and draws but its discs,
/// the same at every size: for the window (HwmPlotPanel) and for an image of it
/// (plot_picture.hpp). Empty without a plot.
struct HwmPlotShown {
  /// The layer's name.
  QString title;
  /// "116 marks · 13 dry".
  QString facts;
  /// Of both axes, "m".
  QString unit;
  QList<HwmStatistic> statistics;
  /// Why there is no regression; empty where there is one.
  QString problem;
  HwmPlotKeys keys;
  HwmPlotLines lines;
  QList<HwmLegendRow> legend;
  /// For a screen reader, in one sentence.
  QString description;
  view::HwmPlotSettings settings;
  friend bool operator==(const HwmPlotShown&, const HwmPlotShown&) = default;
};

}  // namespace mov::app
