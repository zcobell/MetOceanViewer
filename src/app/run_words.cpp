// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/run_words.hpp"

#include <QLocale>
#include <QString>
#include <cstddef>

#include "mov/app/layer_words.hpp"
#include "mov/io/adcirc_ascii.hpp"
#include "mov/view/run_form.hpp"

namespace mov::app::run_words {

namespace {

[[nodiscard]] QString count_text(std::size_t count, const QString& one,
                                 const QString& several) {
  return QStringLiteral("%1 %2").arg(
      QLocale{}.toString(static_cast<qulonglong>(count)),
      count == 1 ? one : several);
}

/// ", 30 min apart"; empty for less than two times.
[[nodiscard]] QString interval_text(const io::AdcircSteps& steps) {
  if (steps.count < 2 or not steps.first or not steps.last or
      *steps.last <= *steps.first) {
    return {};
  }
  const auto interval =
      (*steps.last - *steps.first) / static_cast<qint64>(steps.count - 1);
  return QStringLiteral(", %1 apart")
      .arg(layer_words::length_of_time(QLocale{}, interval));
}

}  // namespace

QString stations(std::size_t count) {
  return count_text(count, QStringLiteral("station"),
                    QStringLiteral("stations"));
}

QString facts(const view::RunForm& form) {
  const io::AdcircSteps& steps = view::steps_of(form);
  return QStringLiteral("%1 · %2%3")
      .arg(stations(view::station_count_of(form)),
           count_text(steps.count, QStringLiteral("time"),
                      QStringLiteral("times")),
           interval_text(steps));
}

}  // namespace mov::app::run_words
