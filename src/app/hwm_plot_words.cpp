// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/hwm_plot_words.hpp"

#include <QList>
#include <QLocale>
#include <QString>
#include <QStringView>
#include <cmath>
#include <cstddef>
#include <optional>
#include <variant>

#include "mov/app/hwm_words.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/pair_moments.hpp"
#include "mov/core/units.hpp"
#include "mov/view/hwm_plot.hpp"

namespace mov::app::hwm_plot_words {

namespace {

constexpr int decimals = 2;

/// What R² is called. In a fit through zero it is about zero, not about the
/// mean of the heights, and so is another quantity.
constexpr QStringView r_squared_through_zero = u"R², about zero";
constexpr QStringView r_squared_with_intercept = u"R²";

[[nodiscard]] QString count(const QLocale& locale, std::size_t n) {
  return locale.toString(static_cast<qulonglong>(n));
}

[[nodiscard]] double slope_of(const core::LinearFit& fit) {
  return std::visit([](const auto& f) { return f.slope; }, fit);
}

}  // namespace

QList<HwmStatistic> statistics(const QLocale& locale,
                               const view::HwmTotals& totals,
                               const view::HwmPlot& plot,
                               core::LengthUnit unit) {
  const std::size_t marks = totals.moments.seen();
  const std::size_t wet = totals.moments.wet().n();
  QList<HwmStatistic> rows{
      {.label = QStringLiteral("Marks"), .value = count(locale, marks)},
      {.label = QStringLiteral("Wet in the model"),
       .value = count(locale, wet)},
      {.label = QStringLiteral("Dry, left out"),
       .value = count(locale, marks - wet)}};
  if (not plot.stats) {
    return rows;
  }
  const core::HwmStats& stats = *plot.stats;
  const QString none = QStringLiteral("Not defined");
  const QStringView r_squared =
      std::holds_alternative<core::ThroughOrigin>(stats.fit)
          ? r_squared_through_zero
          : r_squared_with_intercept;
  const QString intercept = std::visit(
      core::Overloaded{
          [](const core::ThroughOrigin&) { return QStringLiteral("0"); },
          [&](const core::Free& f) {
            return hwm_words::height(locale, f.intercept, unit);
          }},
      stats.fit);
  rows += QList<HwmStatistic>{
      {.label = QStringLiteral("Slope"),
       .value = hwm_words::number(locale, slope_of(stats.fit), decimals)},
      {.label = QStringLiteral("Intercept"), .value = intercept},
      {.label = r_squared.toString(),
       .value = stats.r_squared
                    ? hwm_words::number(locale, *stats.r_squared, decimals)
                    : none},
      {.label = QStringLiteral("Average error"),
       .value = hwm_words::error(locale, stats.mean_error, unit)},
      {.label = QStringLiteral("Std. deviation, σ"),
       .value = stats.error_stddev
                    ? hwm_words::height(locale, *stats.error_stddev, unit)
                    : none}};
  return rows;
}

QString problem(const QLocale& locale, const core::HwmStatsError& error,
                core::Intercept fit) {
  return std::visit(
      core::Overloaded{
          [&](core::NoWetMarks e) {
            switch (e.total) {
              case 0:
                return QStringLiteral("The file has no marks");
              case 1:
                return QStringLiteral("The only mark is dry");
              default:
                return QStringLiteral("All %1 marks are dry")
                    .arg(count(locale, e.total));
            }
          },
          [](core::NonFiniteMoments) {
            return QStringLiteral("The heights are too large: no regression");
          },
          [](core::TooFewForFreeFit) {
            return QStringLiteral("One wet mark: no regression");
          },
          [fit](core::DegenerateObserved) {
            return fit == core::Intercept::free
                       ? QStringLiteral(
                             "All observed heights are equal: no regression")
                       : QStringLiteral(
                             "All observed heights are zero: no regression");
          }},
      error);
}

QString equation(const QLocale& locale, const core::LinearFit& fit,
                 core::LengthUnit unit) {
  QString through_zero =
      QStringLiteral("y = %1 x")
          .arg(hwm_words::number(locale, slope_of(fit), decimals));
  const auto* const free = std::get_if<core::Free>(&fit);
  if (free == nullptr) {
    return through_zero;
  }
  const double intercept = free->intercept.as(unit);
  return QStringLiteral("%1 %2 %3")
      .arg(through_zero,
           intercept < 0.0 and hwm_words::shows_sign(intercept, decimals)
               ? QStringLiteral("−")
               : QStringLiteral("+"),
           hwm_words::number(locale, std::abs(intercept), decimals));
}

}  // namespace mov::app::hwm_plot_words
