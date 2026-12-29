// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/mark_legend.hpp"

#include <QList>
#include <QLocale>
#include <QString>
#include <algorithm>
#include <cstddef>
#include <ranges>

#include "mov/app/mark_words.hpp"
#include "mov/app/to_list.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"
#include "mov/view/mark_payload.hpp"
#include "mov/view/marker.hpp"

namespace mov::app {

int MarkClass::ramp() const noexcept {
  return core::class_index(category_)
      .transform([](std::size_t index) { return static_cast<int>(index); })
      .value_or(-1);
}

int MarkClass::steps() const noexcept {
  return static_cast<int>(view::steps_from_middle(category_));
}

QList<MarkLegendRow> legend_of(const QLocale& locale,
                               const view::MarkPayload& marks,
                               core::LengthUnit unit) {
  const auto row = [&](core::HwmCategory category) {
    const std::size_t marks_in = marks.count(category);
    const QString range =
        mark_words::range(locale, marks.classes(), category, unit);
    const QString count = locale.toString(static_cast<qulonglong>(marks_in));
    return MarkLegendRow{
        .mark_class = MarkClass{category},
        .range = range,
        .count = count,
        .any = marks_in != 0,
        .spoken = QStringLiteral("%1, %2 %3")
                      .arg(range, count,
                           marks_in == 1 ? QStringLiteral("mark")
                                         : QStringLiteral("marks"))};
  };
  // every_hwm_category has the dry one first.
  auto order = core::every_hwm_category;
  std::ranges::rotate(order, order.begin() + 1);
  return to_list(order | std::views::transform(row));
}

}  // namespace mov::app
