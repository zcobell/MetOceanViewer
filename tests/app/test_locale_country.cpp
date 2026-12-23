// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The home country from the system locale (mov/app/locale_country.hpp;
// decision 113).

#include <QLocale>
#include <catch2/catch_test_macros.hpp>

#include "mov/app/locale_country.hpp"
#include "mov/view/country.hpp"

using mov::app::locale_country;

TEST_CASE("a locale's country", "[app][locale]") {
  CHECK(locale_country(QLocale{QLocale::English, QLocale::UnitedStates}) ==
        mov::view::united_states);
  CHECK(locale_country(QLocale{QLocale::French, QLocale::Canada}) ==
        mov::view::CountryCode::make("CA"));
  CHECK(locale_country(QLocale{QLocale::German, QLocale::Germany}) ==
        mov::view::CountryCode::make("DE"));
  // No country: the C locale, and a region with no two-letter code.
  CHECK_FALSE(locale_country(QLocale::c()).has_value());
  CHECK_FALSE(
      locale_country(QLocale{QLocale::English, QLocale::World}).has_value());
}
