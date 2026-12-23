// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/locale_country.hpp"

#include <QLocale>
#include <QString>
#include <optional>

#include "mov/view/country.hpp"

namespace mov::app {

std::optional<view::CountryCode> locale_country(const QLocale& locale) {
  if (locale.territory() == QLocale::AnyTerritory) {
    return std::nullopt;
  }
  const QString code = QLocale::territoryToCode(locale.territory());
  return view::CountryCode::make(code.toStdString());
}

}  // namespace mov::app
