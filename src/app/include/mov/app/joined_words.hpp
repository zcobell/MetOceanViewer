// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <QStringList>

namespace mov::app {

/// "a", "a and b", "a, b and c".
[[nodiscard]] inline QString joined_words(const QStringList& words) {
  return words.size() < 2
             ? words.join(QString{})
             : QStringLiteral("%1 and %2")
                   .arg(
                       words.first(words.size() - 1).join(QStringLiteral(", ")),
                       words.back());
}

}  // namespace mov::app
