// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/place_words.hpp"

#include <QLatin1Char>
#include <QString>
#include <cmath>

#include "mov/core/geo.hpp"

namespace mov::app::place_words {

QString position(const core::Location& at) {
  return QStringLiteral("%1° %2, %3° %4")
      .arg(std::abs(at.lat()), 0, 'f', 3)
      .arg(at.lat() < 0 ? QLatin1Char('S') : QLatin1Char('N'))
      .arg(std::abs(at.lon()), 0, 'f', 3)
      .arg(at.lon() < 0 ? QLatin1Char('W') : QLatin1Char('E'));
}

}  // namespace mov::app::place_words
