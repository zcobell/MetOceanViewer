// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <QStringList>
#include <string_view>

#include "mov/app/to_qstring.hpp"
#include "mov/fetch/describe.hpp"

namespace mov::app {

/// `text` from outside as one line in which nothing is hidden: a line end is a
/// space, and what cannot be seen is written out (fetch::printable). A `\`
/// stays one, so that a line made of a line is the same.
[[nodiscard]] inline QString plain_line(std::string_view text) {
  QStringList parts = to_qstring(text).simplified().split(u'\\');
  for (QString& part : parts) {
    part = to_qstring(fetch::printable(part.toStdString()));
  }
  return parts.join(u'\\');
}

}  // namespace mov::app
