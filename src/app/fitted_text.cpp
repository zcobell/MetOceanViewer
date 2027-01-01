// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/fitted_text.hpp"

#include <QSizeF>
#include <QString>
#include <QtCore/QtTypes>
#include <algorithm>
#include <functional>
#include <ranges>

#include "mov/app/chart_picture.hpp"

namespace mov::app {

QString fitted_text(
    const std::function<QSizeF(const QString&, PictureFont)>& text_size,
    const QString& text, PictureFont font, double room, const QString& end) {
  QString whole = text + end;
  if (whole.isEmpty() or text_size(whole, font).width() <= room) {
    return whole;
  }
  if (not end.isEmpty() and text_size(u'…' + end, font).width() > room) {
    return fitted_text(text_size, whole, font, room);
  }
  const auto cut = [&text, &end](qsizetype length) {
    // Not between the halves of a surrogate pair.
    const bool split = length > 0 and text[length - 1].isHighSurrogate();
    return text.first(split ? length - 1 : length).trimmed() + u'…' + end;
  };
  const auto lengths = std::views::iota(qsizetype{0}, text.size());
  const auto too_long =
      std::ranges::partition_point(lengths, [&](qsizetype length) {
        return text_size(cut(length), font).width() <= room;
      });
  return cut(std::max(qsizetype{0}, *too_long - 1));
}

}  // namespace mov::app
