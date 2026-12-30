// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/mark_breaks.hpp"

#include <QLocale>
#include <QObject>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>

#include "mov/app/layer_words.hpp"
#include "mov/app/mark_legend.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/app/typed_number.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/units.hpp"
#include "mov/view/class_limits.hpp"

namespace mov::app {

namespace {

/// What a field has of `limit`: "−0.5"; or what was typed. Without group
/// separators, which typed_number does not read: one digit typed into "1,500"
/// would make it no number.
[[nodiscard]] QString text_of(const view::ClassLimit& limit,
                              core::MarkUnit unit) {
  return std::visit(
      core::Overloaded{
          [unit](core::Length exact) {
            QLocale locale;
            locale.setNumberOptions(QLocale::OmitGroupSeparator);
            const double value = exact.as(core::length_unit(unit));
            const QString size = layer_words::amount(locale, std::abs(value));
            return value < 0.0 ? layer_words::below_zero(size) : size;
          },
          [](const view::TypedLimit& typed) { return to_qstring(typed.text); }},
      limit);
}

}  // namespace

MarkBreaks::MarkBreaks(QObject* parent) : QObject{parent} {}

MarkBreaks::~MarkBreaks() = default;

void MarkBreaks::show(std::optional<view::ClassLimits> limits) {
  if (limits_ != limits) {
    limits_ = std::move(limits);
    Q_EMIT changed();
  }
}

void MarkBreaks::type(int index, const QString& text) {
  if (not limits_ or index < 0 or
      std::cmp_greater_equal(index, limits_->limits.size())) {
    return;
  }
  view::ClassLimit& limit = limits_->limits[static_cast<std::size_t>(index)];
  if (text_of(limit, limits_->unit) != text) {
    limit = view::TypedLimit{.text = text.toStdString(),
                             .number = typed_number(text)};
    Q_EMIT changed();
    Q_EMIT edited();
  }
}

void MarkBreaks::reset() {
  if (limits_) {
    show(view::limits_of(core::ErrorClasses::defaults(limits_->unit),
                         limits_->unit));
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

std::optional<core::ErrorClasses> MarkBreaks::classes() const {
  const auto entered = limits_.transform(&view::classes_of);
  return entered and *entered ? std::optional{**entered} : std::nullopt;
}

std::optional<view::LimitProblem> MarkBreaks::fault() const {
  const auto entered = limits_.transform(&view::classes_of);
  return entered and not *entered ? std::optional{entered->error()}
                                  : std::nullopt;
}

QStringList MarkBreaks::texts() const {
  if (not limits_) {
    return {};
  }
  return to_list(limits_->limits |
                 std::views::transform([this](const view::ClassLimit& limit) {
                   return text_of(limit, limits_->unit);
                 }));
}

QString MarkBreaks::unit() const {
  return limits_
      .transform([](const view::ClassLimits& limits) {
        return to_qstring(core::symbol(core::length_unit(limits.unit)));
      })
      .value_or(QString{});
}

int MarkBreaks::problemAt() const {
  return fault()
      .transform(
          [](const view::LimitProblem& p) { return static_cast<int>(p.at); })
      .value_or(-1);
}

QString MarkBreaks::problem() const {
  const std::optional<view::LimitProblem> wrong = fault();
  if (not wrong) {
    return {};
  }
  switch (wrong->why) {
    case view::LimitProblem::Why::no_number:
      return QStringLiteral("Enter a number.");
    case view::LimitProblem::Why::too_large:
      return QStringLiteral("This is too large.");
    case view::LimitProblem::Why::not_rising:
      return QStringLiteral("This limit must be above the one before it, %1.")
          .arg(texts()[static_cast<qsizetype>(wrong->at) - 1].trimmed());
  }
  std::unreachable();  // the switch is total
}

}  // namespace mov::app
