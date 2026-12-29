// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/mark_breaks.hpp"

#include <QChar>
#include <QLocale>
#include <QObject>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <expected>
#include <optional>
#include <ranges>

#include "mov/app/layer_words.hpp"
#include "mov/app/mark_legend.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/app/typed_number.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"

namespace mov::app {

namespace {

/// "−0.5", with the minus sign.
[[nodiscard]] QString break_text(core::Length at, core::MarkUnit unit) {
  const double value = at.as(core::length_unit(unit));
  const QString amount = layer_words::amount(QLocale{}, std::abs(value));
  return value < 0.0 ? QChar{0x2212} + amount : amount;
}

}  // namespace

MarkBreaks::MarkBreaks(QObject* parent) : QObject{parent} {}

MarkBreaks::~MarkBreaks() = default;

void MarkBreaks::fill(const core::ErrorClasses& classes, core::MarkUnit unit) {
  unit_ = unit;
  fields_ = core::to_vector(
      classes.breaks() | std::views::transform([unit](core::Length at) {
        return Field{.text = break_text(at, unit), .exact = at};
      }));
  Q_EMIT changed();
}

void MarkBreaks::clear() {
  if (not fields_.empty()) {
    fields_.clear();
    Q_EMIT changed();
  }
}

void MarkBreaks::type(int index, const QString& text) {
  if (index < 0 or static_cast<std::size_t>(index) >= fields_.size()) {
    return;
  }
  Field& field = fields_[static_cast<std::size_t>(index)];
  if (field.text != text) {
    field = Field{.text = text, .exact = std::nullopt};
    Q_EMIT changed();
    Q_EMIT edited();
  }
}

void MarkBreaks::reset() {
  if (not fields_.empty()) {
    fill(core::ErrorClasses::defaults(unit_), unit_);
    Q_EMIT edited();
  }
}

// QML calls it on an instance.
// NOLINTNEXTLINE(readability-convert-member-functions-to-static)
MarkClass MarkBreaks::classAt(int index) const {
  const auto found = std::ranges::find(
      core::every_hwm_category, index,
      [](core::HwmCategory category) { return MarkClass{category}.ramp(); });
  return index >= 0 and found != core::every_hwm_category.end()
             ? MarkClass{*found}
             : MarkClass{};
}

std::optional<MarkBreaks::Entered> MarkBreaks::entered() const {
  core::ErrorClasses::Breaks breaks{};
  if (fields_.size() != breaks.size()) {
    return std::nullopt;
  }
  const core::LengthUnit unit = core::length_unit(unit_);
  // A loop: it ends at the first field that is no height.
  for (std::size_t i = 0; i < breaks.size(); ++i) {
    const Field& field = fields_[i];
    const std::optional<double> typed = field.text.trimmed().isEmpty()
                                            ? std::nullopt
                                            : typed_number(field.text);
    // A break beyond any height splits nothing.
    const auto height = typed
                            ? core::checked_elevation(*typed, unit)
                            : std::unexpected{core::ElevationError::not_finite};
    if (not height) {
      const bool too_large =
          height.error() == core::ElevationError::out_of_range;
      return std::unexpected{
          Problem{.at = i,
                  .why = too_large ? QStringLiteral("This is too large.")
                                   : QStringLiteral("Enter a number.")}};
    }
    breaks[i] = field.exact.value_or(*height);
  }
  if (const auto at = core::ErrorClasses::first_not_rising(breaks)) {
    return std::unexpected{Problem{
        .at = *at,
        .why = QStringLiteral("This limit must be above the one before it, %1.")
                   .arg(fields_[*at - 1].text.trimmed())}};
  }
  // They are finite and rise.
  return core::ErrorClasses::make(breaks).value();
}

std::optional<core::ErrorClasses> MarkBreaks::classes() const {
  const std::optional<Entered> now = entered();
  return now and *now ? std::optional{**now} : std::nullopt;
}

std::optional<MarkBreaks::Problem> MarkBreaks::fault() const {
  const std::optional<Entered> now = entered();
  return now and not *now ? std::optional{now->error()} : std::nullopt;
}

QStringList MarkBreaks::texts() const {
  return to_list(fields_ | std::views::transform(&Field::text));
}

QString MarkBreaks::unit() const {
  return fields_.empty() ? QString{}
                         : to_qstring(core::symbol(core::length_unit(unit_)));
}

int MarkBreaks::problemAt() const {
  return fault()
      .transform([](const Problem& p) { return static_cast<int>(p.at); })
      .value_or(-1);
}

QString MarkBreaks::problem() const {
  return fault()
      .transform([](const Problem& p) { return p.why; })
      .value_or(QString{});
}

}  // namespace mov::app
