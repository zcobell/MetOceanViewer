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
#include <ranges>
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
  const auto before_extension = parts | std::views::drop(1) |
                                std::views::take_while([](const QString& part) {
                                  return part.size() > 1;
                                });
  const auto region = std::ranges::find(before_extension, 2, &QString::size);
  return region != before_extension.end()
             ? view::CountryCode::make((*region).toUpper().toStdString())
             : std::nullopt;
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
