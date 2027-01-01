// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/hwm_plot_keys.hpp"

#include <QLocale>
#include <QString>
#include <optional>

#include "mov/app/hwm_plot_words.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/units.hpp"
#include "mov/view/hwm_plot.hpp"

namespace mov::app::hwm_plot_keys {

QString observed() { return QStringLiteral("Observed"); }
QString modeled() { return QStringLiteral("Modeled"); }
QString difference() { return QStringLiteral("Modeled − observed"); }

HwmPlotKeys keys(const QLocale& locale, const view::HwmPlot& plot,
                 std::optional<core::MarkBand> band, core::LengthUnit unit) {
  return {
      .regression = plot.stats ? QStringLiteral("Regression, %1")
                                     .arg(hwm_plot_words::equation(
                                         locale, plot.stats->fit, unit))
                               : QString{},
      .agreement = plot.axes ? QStringLiteral("Modeled = observed") : QString{},
      .band = plot.band and band
                  ? QStringLiteral("Average error ± %1 σ")
                        .arg(locale.toString(static_cast<int>(*band)))
                  : QString{}};
}

}  // namespace mov::app::hwm_plot_keys
