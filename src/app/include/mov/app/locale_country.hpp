// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLocale>
#include <QStringList>
#include <optional>

#include "mov/view/country.hpp"

/// The home country: the country the system says the user is in. Its region
/// is first in the Data panel, with its own networks first there, and a first
/// run shows that region's networks.
///
/// Which of QLocale's two answers holds it depends on the platform (Qt 6.11's
/// qlocale_unix.cpp, qlocale_mac.mm and qlocale_win.cpp):
///
/// - Linux: the languages. QLocale::system() is made from the locale's name,
///   and QLocale replaces a language and country it has no data for together
///   with ones it has: de_CA's territory() is Germany. uiLanguages() keeps
///   the names as LANGUAGE, LC_ALL, LC_MESSAGES or LANG have them.
/// - macOS: the territory, the Region of System Settings, which Qt passes on
///   as it is. uiLanguages() is the preferred languages, chosen apart from
///   it.
/// - Windows: the territory, that of the regional format, which Qt passes on
///   as it is. uiLanguages() is the preferred or display languages: "en-US"
///   on many a computer outside the United States.
namespace mov::app {

/// The country the first of `languages` (BCP 47 tags, QLocale::uiLanguages)
/// names; nullopt when it names none ("en", "C") or a wider region
/// ("es-419").
[[nodiscard]] std::optional<view::CountryCode> language_country(
    const QStringList& languages);

/// The country of `territory`; nullopt for none (the C locale's) and for a
/// region with no two-letter code ("World").
[[nodiscard]] std::optional<view::CountryCode> territory_country(
    QLocale::Territory territory);

/// The country whose networks serve `country`: the United States for its
/// territories (Puerto Rico, Guam, the U.S. Virgin Islands, American Samoa,
/// the Northern Mariana Islands and the minor outlying islands), where its
/// agencies run the gauges; otherwise `country`.
[[nodiscard]] view::CountryCode served_by(view::CountryCode country);

/// The home country of this computer, from the answer that holds it on this
/// platform (on Linux the languages, then the territory), with served_by;
/// nullopt when the system names none.
[[nodiscard]] std::optional<view::CountryCode> system_country();

}  // namespace mov::app
