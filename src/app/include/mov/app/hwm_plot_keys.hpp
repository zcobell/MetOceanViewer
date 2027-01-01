// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLocale>
#include <QObject>
#include <QString>
#include <optional>

#include "mov/core/hwm_stats.hpp"
#include "mov/core/units.hpp"
#include "mov/view/hwm_plot.hpp"

namespace mov::app {

/// What the lines of a scatter plot are, each empty where there is no such
/// line. Registered for QML by ui as the value type `hwmPlotKeys`.
struct HwmPlotKeys {
  Q_GADGET
  /// "Regression, y = 1.10 x".
  Q_PROPERTY(QString regression MEMBER regression FINAL)
  /// "Modeled = observed".
  Q_PROPERTY(QString agreement MEMBER agreement FINAL)
  /// "Average error ± 2 σ".
  Q_PROPERTY(QString band MEMBER band FINAL)

 public:
  QString regression;
  QString agreement;
  QString band;

  friend bool operator==(const HwmPlotKeys&, const HwmPlotKeys&) = default;
};

/// The names at a scatter plot of high-water marks, for the window and for an
/// image of it alike. Its statistics' are in hwm_plot_words.hpp.
namespace hwm_plot_keys {

/// Of the axes: "Observed" and "Modeled".
[[nodiscard]] QString observed();
[[nodiscard]] QString modeled();
/// What the classes are of: "Modeled − observed".
[[nodiscard]] QString difference();

/// Of the lines of `plot`, heights in `unit`. `band` is the one asked for.
[[nodiscard]] HwmPlotKeys keys(const QLocale& locale, const view::HwmPlot& plot,
                               std::optional<core::MarkBand> band,
                               core::LengthUnit unit);

}  // namespace hwm_plot_keys

}  // namespace mov::app
