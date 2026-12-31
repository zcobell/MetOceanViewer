// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/hwm_legend.hpp"

#include <QList>
#include <QLocale>
#include <QString>
#include <algorithm>
#include <cstddef>
#include <ranges>

#include "mov/app/hwm_words.hpp"
#include "mov/app/to_list.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"
#include "mov/view/hwm_payload.hpp"
#include "mov/view/marker.hpp"

namespace mov::app {

int HwmClass::ramp() const noexcept {
  return core::class_index(category_)
      .transform([](std::size_t index) { return static_cast<int>(index); })
      .value_or(-1);
}

double HwmClass::share() const noexcept {
  return view::hwm_size_share(category_);
}

QList<HwmLegendRow> legend_of(const QLocale& locale,
                              const view::HwmPayload& marks,
                              core::LengthUnit unit) {
  const std::size_t most =
      std::ranges::max(core::every_error_class |
                       std::views::transform([&](core::HwmCategory category) {
                         return marks.count(category);
                       }));
  const auto row = [&](core::HwmCategory category) {
    const std::size_t marks_in = marks.count(category);
    const QString range =
        hwm_words::range(locale, marks.classes(), category, unit);
    const QString count = locale.toString(static_cast<qulonglong>(marks_in));
    return HwmLegendRow{
        .hwm_class = HwmClass{category},
        .range = range,
        .count = count,
        .any = marks_in != 0,
        .bar_share =
            category == core::HwmCategory::dry or most == 0
                ? 0.0
                : static_cast<double>(marks_in) / static_cast<double>(most),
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
