// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/import_report.hpp"

#include <QLatin1Char>
#include <QLocale>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace mov::app {

void ImportReport::warn(const QString& line) {
  ++warning_count_;
  if (warnings_.size() < most_lines) {
    warnings_ << line;
  }
}

bool ImportReport::warn(std::uint64_t file, OfFile what, const QString& line) {
  const std::pair of{file, what};
  const auto place = std::ranges::lower_bound(told_, of);
  if (place != told_.end() and *place == of) {
    return false;
  }
  told_.insert(place, of);
  warn(line);
  return true;
}

bool ImportReport::note(const QString& line) {
  const bool first = not notes_.contains(line);
  if (first) {
    notes_ << line;
  }
  return first;
}

void ImportReport::seen() {
  warnings_.clear();
  warning_count_ = 0;
  notes_.clear();
}

QString ImportReport::text() const {
  QStringList lines = warnings_;
  if (const std::size_t more =
          warning_count_ - static_cast<std::size_t>(warnings_.size());
      more > 0) {
    lines << (more == 1 ? QStringLiteral("And 1 more warning.")
                        : QStringLiteral("And %1 more warnings.")
                              .arg(QLocale{}.toString(
                                  static_cast<qulonglong>(more))));
  }
  return (lines + notes_).join(QLatin1Char{'\n'});
}

}  // namespace mov::app
