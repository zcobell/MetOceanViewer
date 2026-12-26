// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_color.hpp"

#include <QChar>
#include <QString>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/series_display.hpp"

namespace mov::app {

QString letter_of(view::CompareSlot slot) {
  return QString{QLatin1Char{slot.letter()}};
}

QString ChartColor::palette() const {
  return std::visit(
      core::Overloaded{
          [](view::SeriesColor) { return QStringLiteral("series"); },
          [](view::CompareSlot) { return QStringLiteral("compare"); }},
      kind_);
}

int ChartColor::index() const {
  return std::visit(
      core::Overloaded{
          [](view::SeriesColor c) { return int{c.index}; },
          [](view::CompareSlot s) { return static_cast<int>(s.index()); }},
      kind_);
}

QString ChartColor::letter() const {
  return slot().transform(letter_of).value_or(QString{});
}

}  // namespace mov::app
