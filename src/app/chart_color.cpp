// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_color.hpp"

#include <QChar>
#include <QString>
#include <variant>

#include "mov/app/layer_color.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/layer_color.hpp"
#include "mov/view/series_display.hpp"

namespace mov::app {

QString letter_of(view::CompareSlot slot) {
  return QString{QLatin1Char{slot.letter()}};
}

QString ChartColor::palette() const {
  return std::visit(
      core::Overloaded{
          [](view::SeriesColor) { return QStringLiteral("series"); },
          [](view::CompareSlot) { return QStringLiteral("compare"); },
          [](const view::LayerColor&) { return QStringLiteral("layer"); }},
      kind_);
}

int ChartColor::index() const {
  return std::visit(
      core::Overloaded{
          [](view::SeriesColor c) { return int{c.index}; },
          [](view::CompareSlot s) { return static_cast<int>(s.index()); },
          [](const view::LayerColor& c) { return LayerColor{c}.slot(); }},
      kind_);
}

QString ChartColor::own() const {
  const auto* const layer = std::get_if<view::LayerColor>(&kind_);
  return layer != nullptr ? LayerColor{*layer}.own() : QString{};
}

QString ChartColor::letter() const {
  return slot().transform(letter_of).value_or(QString{});
}

}  // namespace mov::app
