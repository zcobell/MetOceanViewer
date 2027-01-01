// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QString>

#include "mov/app/hwm_legend.hpp"
#include "mov/app/hwm_plot_keys.hpp"
#include "mov/app/hwm_plot_surface.hpp"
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
  /// The classes with how many marks each has. Without the dry marks, which are
  /// not in the plot, but among the statistics.
  QList<HwmLegendRow> classes;
  /// For a screen reader, in one sentence.
  QString description;
  view::HwmPlotSettings settings;
  friend bool operator==(const HwmPlotShown&, const HwmPlotShown&) = default;
};

/// A plot with its discs. Both parts are of one state of the layer and its
/// settings: the ticks and lines are of the axes that `content` has.
struct HwmPlotted {
  HwmPlotShown shown;
  HwmPlotContent content;
};

}  // namespace mov::app
