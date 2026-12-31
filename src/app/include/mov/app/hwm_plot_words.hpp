// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QLocale>
#include <QObject>
#include <QString>

#include "mov/core/hwm_stats.hpp"
#include "mov/core/units.hpp"
#include "mov/view/hwm_plot.hpp"

namespace mov::app {

/// A row of the statistics beside a scatter plot. Registered for QML by ui as
/// the value type `hwmStatistic`.
struct HwmStatistic {
  Q_GADGET
  /// "Average error".
  Q_PROPERTY(QString label MEMBER label FINAL)
  /// "+0.21 m"; "Not defined" for one that these marks do not have.
  Q_PROPERTY(QString value MEMBER value FINAL)

 public:
  QString label;
  QString value;

  friend bool operator==(const HwmStatistic&, const HwmStatistic&) = default;
};

/// The words beside a scatter plot of high-water marks. Heights are in `unit`.
namespace hwm_plot_words {

/// The counts of the marks, then, where there is a regression, what it and the
/// errors are.
[[nodiscard]] QList<HwmStatistic> statistics(const QLocale& locale,
                                             const view::HwmTotals& totals,
                                             const view::HwmPlot& plot,
                                             core::LengthUnit unit);

/// Why there is no regression: "All 12 marks are dry", "One wet mark: no
/// regression". `fit` is the one asked for.
[[nodiscard]] QString problem(const QLocale& locale,
                              const core::HwmStatsError& error,
                              core::Intercept fit);

/// "y = 1.10 x", "y = 1.21 x − 0.33".
[[nodiscard]] QString equation(const QLocale& locale,
                               const core::LinearFit& fit,
                               core::LengthUnit unit);

}  // namespace hwm_plot_words

}  // namespace mov::app
