// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/typed_number.hpp"

#include <QChar>
#include <QLatin1Char>
#include <QLocale>
#include <QString>
#include <cmath>
#include <optional>

namespace mov::app {

std::optional<double> typed_number(QString text) {
  text = text.trimmed();
  text.replace(QChar{0x2212}, QLatin1Char{'-'});  // the minus sign
  if (text.isEmpty()) {
    return 0.0;
  }
  // A loop over two locales. Without group separators: "1.234" is not 1234
  // where the decimal sign is a comma.
  for (QLocale locale : {QLocale{}, QLocale::c()}) {
    locale.setNumberOptions(QLocale::RejectGroupSeparator);
    bool ok = false;
    const double value = locale.toDouble(text, &ok);
    if (ok and std::isfinite(value)) {
      return value;
    }
  }
  return std::nullopt;
}

}  // namespace mov::app
