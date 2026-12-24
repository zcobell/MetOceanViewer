// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The home country (mov/app/locale_country.hpp; decision 113): what a
// language list and a territory name, and the United States' territories.

#include <QLocale>
#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <string_view>

#include "mov/app/locale_country.hpp"
#include "mov/test/must.hpp"
#include "mov/view/country.hpp"

using mov::app::language_country;
using mov::app::served_by;
using mov::app::territory_country;
using mov::view::CountryCode;

namespace {

CountryCode code(std::string_view letters) {
  return mov::test::must(CountryCode::make(letters));
}

}  // namespace

TEST_CASE("the country of a language list", "[app][locale]") {
  // What Qt gives for LANG=de_CA.UTF-8.
  CHECK(language_country({QStringLiteral("de-Latn-CA"), QStringLiteral("de-CA"),
                          QStringLiteral("de-Latn-DE"),
                          QStringLiteral("de")}) == code("CA"));
  CHECK(language_country({QStringLiteral("en-US")}) == code("US"));
  CHECK(language_country({QStringLiteral("ca-ES-valencia")}) == code("ES"));
  // Only the first language counts.
  CHECK_FALSE(
      language_country({QStringLiteral("en"), QStringLiteral("fr-CA")}));
  // Latin America is no country, nor are a language, C and an extension.
  for (const char* const none : {"es-419", "en", "C", "en-x-us", ""}) {
    INFO(none);
    CHECK_FALSE(language_country({QString::fromUtf8(none)}));
  }
  CHECK_FALSE(language_country({}));
}

TEST_CASE("Qt gives a language it has no data for in a country another one",
          "[app][locale]") {
  // Why Linux's home country is the language list's.
  const QLocale german_in_canada{QStringLiteral("de_CA")};
  CHECK(german_in_canada.territory() == QLocale::Germany);
}

TEST_CASE("the country of a territory", "[app][locale]") {
  CHECK(territory_country(QLocale::UnitedStates) == code("US"));
  CHECK(territory_country(QLocale::Canada) == code("CA"));
  CHECK_FALSE(territory_country(QLocale::AnyTerritory));
  CHECK_FALSE(territory_country(QLocale::World));
  CHECK_FALSE(territory_country(QLocale::LatinAmerica));
}

TEST_CASE("the United States' territories are served by its networks",
          "[app][locale]") {
  for (const char* const territory : {"PR", "GU", "VI", "AS", "MP", "UM"}) {
    INFO(territory);
    CHECK(served_by(code(territory)) == mov::view::united_states);
  }
  CHECK(served_by(code("CA")) == code("CA"));
  CHECK(served_by(mov::view::united_states) == mov::view::united_states);
}

TEST_CASE("this computer's home country is a country or none",
          "[app][locale]") {
  // Its value is the machine's; a territory is already its country.
  const std::optional<CountryCode> home = mov::app::system_country();
  CHECK(home.transform(served_by) == home);
}
