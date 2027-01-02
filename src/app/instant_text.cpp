// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/instant_text.hpp"

#include <QDate>
#include <QDateTime>
#include <QString>
#include <QTime>
#include <QTimeZone>
#include <chrono>
#include <expected>
#include <utility>

#include "mov/core/time.hpp"
#include "mov/view/civil_time.hpp"

namespace mov::app {

std::expected<core::Time, InstantProblem> read_instant(const QString& text,
                                                       const QTimeZone& zone) {
  const auto wall = view::parse_civil_time(text.toStdString());
  if (not wall) {
    return std::unexpected{InstantProblem::not_a_time};
  }
  const auto minutes = wall->time_of_day.count();
  constexpr int minutes_per_hour = 60;
  const QDate date{static_cast<int>(wall->date.year()),
                   static_cast<int>(static_cast<unsigned>(wall->date.month())),
                   static_cast<int>(static_cast<unsigned>(wall->date.day()))};
  const QTime time{static_cast<int>(minutes / minutes_per_hour),
                   static_cast<int>(minutes % minutes_per_hour)};
  const QDateTime t{date, time, zone};
  // Qt moves a time in the gap past it.
  if (not t.isValid() or t.date() != date or t.time() != time) {
    return std::unexpected{InstantProblem::skipped};
  }
  return core::Time{std::chrono::milliseconds{t.toMSecsSinceEpoch()}};
}

QString problem_text(InstantProblem problem) {
  switch (problem) {
    case InstantProblem::not_a_time:
      return QStringLiteral("Not a date and time");
    case InstantProblem::skipped:
      return QStringLiteral("The clocks skip that time");
  }
  std::unreachable();  // the switch is total
}

QString instant_text(core::Time at, const QTimeZone& zone) {
  const QDateTime t =
      QDateTime::fromMSecsSinceEpoch(at.time_since_epoch().count(), zone);
  const QDate d = t.date();
  const QTime time = t.time();
  return QString::fromStdString(view::format_civil_time(
      {.date = std::chrono::year{d.year()} /
               std::chrono::month{static_cast<unsigned>(d.month())} /
               std::chrono::day{static_cast<unsigned>(d.day())},
       .time_of_day = std::chrono::hours{time.hour()} +
                      std::chrono::minutes{time.minute()}}));
}

}  // namespace mov::app
