// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QString>
#include <QtCore/QtTypes>
#include <string_view>

#include "mov/app/plain_line.hpp"

namespace mov::app {

/// Room for any name that is worth reading.
inline constexpr qsizetype longest_layer_name = 255;

/// The name that a layer gets from `text`, whoever wrote it: a plain_line of at
/// most longest_layer_name; empty when nothing in it can be seen. A name made
/// of a name is the same, so that a session's layers come back as they were
/// called.
[[nodiscard]] inline QString layer_name(std::string_view text) {
  QString name = plain_line(text);
  if (name.size() > longest_layer_name) {
    const bool splits_pair = name.at(longest_layer_name - 1).isHighSurrogate();
    name.truncate(splits_pair ? longest_layer_name - 1 : longest_layer_name);
  }
  // A cut can end it with a space.
  return name.trimmed();
}

}  // namespace mov::app
