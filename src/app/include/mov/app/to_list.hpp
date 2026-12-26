// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <ranges>
#include <utility>

namespace mov::app {

/// The elements of `range`, in order, in a QList (QStringList is one of
/// QString, QVariantList one of QVariant): core::to_vector for Qt's list, for
/// the reasons given there.
template <std::ranges::input_range R>
[[nodiscard]] QList<std::ranges::range_value_t<R>> to_list(R&& range) {
  QList<std::ranges::range_value_t<R>> out;
  if constexpr (std::ranges::sized_range<R>) {
    out.reserve(static_cast<qsizetype>(std::ranges::size(range)));
  }
  for (auto&& element : std::forward<R>(range)) {
    out.push_back(std::forward<decltype(element)>(element));
  }
  return out;
}

}  // namespace mov::app
