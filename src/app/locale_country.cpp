// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/locale_country.hpp"

#include <QChar>
#include <QLocale>
#include <QStringList>
#include <QtCore/QtSystemDetection>
#include <algorithm>
#include <array>
#include <optional>
#include <string_view>

#include "mov/view/country.hpp"

namespace mov::app {

std::optional<view::CountryCode> language_country(
    const QStringList& languages) {
  if (languages.isEmpty()) {
    return std::nullopt;
  }
  // language[-script][-region][-variant...][-x-...]: the region is the one
  // part of two letters before any part of one (which starts an extension).
  const QStringList parts = languages.front().split(u'-');
  for (qsizetype i = 1; i < parts.size() and parts[i].size() > 1; ++i) {
    if (parts[i].size() == 2) {
      return view::CountryCode::make(parts[i].toUpper().toStdString());
    }
  }
  return std::nullopt;
}

std::optional<view::CountryCode> territory_country(
    QLocale::Territory territory) {
  if (territory == QLocale::AnyTerritory) {
    return std::nullopt;
  }
  return view::CountryCode::make(
      QLocale::territoryToCode(territory).toStdString());
}

view::CountryCode served_by(view::CountryCode country) {
  using namespace std::string_view_literals;
  constexpr std::array territories{"AS"sv, "GU"sv, "MP"sv,
                                   "PR"sv, "UM"sv, "VI"sv};
  return std::ranges::contains(territories, country.view())
             ? view::united_states
             : country;
}

std::optional<view::CountryCode> system_country() {
  const QLocale system = QLocale::system();
#if defined(Q_OS_WIN) || defined(Q_OS_DARWIN)
  const std::optional<view::CountryCode> named = std::nullopt;
#else
  const std::optional<view::CountryCode> named =
      language_country(system.uiLanguages());
#endif
  return named
      .or_else([&system] { return territory_country(system.territory()); })
      .transform(served_by);
}

}  // namespace mov::app
