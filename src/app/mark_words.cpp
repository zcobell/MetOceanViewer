// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/mark_words.hpp"

#include <QLocale>
#include <QString>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "mov/app/layer_words.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"
#include "mov/view/class_limits.hpp"

namespace mov::app::mark_words {

namespace {

/// Of a height and of an error: what a survey states.
constexpr int height_decimals = 2;

/// Whether `value` still has a sign once it is written with `decimals`.
[[nodiscard]] bool shows_sign(double value, int decimals) {
  return std::abs(value) >= 0.5 * std::pow(10.0, -decimals);
}

/// `value` with its minus sign, and none before a 0.
[[nodiscard]] QString number(const QLocale& locale, double value,
                             int decimals) {
  const QString amount = locale.toString(std::abs(value), 'f', decimals);
  return value < 0.0 and shows_sign(value, decimals)
             ? layer_words::below_zero(amount)
             : amount;
}

[[nodiscard]] QString with_unit(const QString& number, core::LengthUnit unit) {
  return QStringLiteral("%1 %2").arg(number, to_qstring(core::symbol(unit)));
}

}  // namespace

QString height(const QLocale& locale, core::Length height,
               core::LengthUnit unit) {
  return with_unit(number(locale, height.as(unit), height_decimals), unit);
}

QString error(const QLocale& locale, core::Length error,
              core::LengthUnit unit) {
  const double value = error.as(unit);
  const QString text = with_unit(number(locale, value, height_decimals), unit);
  return value > 0.0 and shows_sign(value, height_decimals)
             ? QStringLiteral("+") + text
             : text;
}

QString depth(const QLocale& locale, const core::HighWaterMark& mark,
              core::LengthUnit unit) {
  const core::Length over = mark.observed - mark.ground;
  const double value = over.as(unit);
  return value < 0.0 and shows_sign(value, height_decimals)
             ? QString{}
             : height(locale, over, unit);
}

QString range(const QLocale& locale, const core::ErrorClasses& classes,
              core::HwmCategory category, core::LengthUnit unit) {
  const std::optional<std::size_t> index = core::class_index(category);
  if (not index) {
    return QStringLiteral("dry in the model");
  }
  const auto breaks = classes.breaks();
  const auto at = [&, decimals =
                          view::break_decimals(classes, unit)](std::size_t i) {
    return number(locale, breaks[i].as(unit), decimals);
  };
  const std::size_t last = breaks.size();
  if (*index == 0) {
    return QStringLiteral("below %1").arg(with_unit(at(0), unit));
  }
  if (*index == last) {
    return QStringLiteral("%1 or more").arg(with_unit(at(last - 1), unit));
  }
  return QStringLiteral("%1 to %2")
      .arg(at(*index - 1), with_unit(at(*index), unit));
}

QString name(const QLocale& locale, std::uint32_t mark) {
  return QStringLiteral("Mark %1").arg(
      locale.toString(static_cast<qulonglong>(mark) + 1));
}

QString label(const QLocale& locale, std::uint32_t place,
              const core::HighWaterMark& mark, core::LengthUnit unit) {
  const std::optional<core::Length> off = core::modeled_error(mark);
  return QStringLiteral("%1 · %2").arg(
      name(locale, place),
      off ? error(locale, *off, unit) : QStringLiteral("dry"));
}

}  // namespace mov::app::mark_words
