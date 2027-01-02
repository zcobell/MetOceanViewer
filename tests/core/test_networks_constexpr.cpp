// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// The list of the networks, and what each says of itself.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <concepts>
#include <string>
#include <string_view>

#include "mov/core/provider/network.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/core/type_list.hpp"

namespace core = mov::core;
namespace provider = mov::core::provider;

namespace {

template <class P>
constexpr bool accepts(std::string_view id) {
  return core::StationId<P>::make(id).has_value();
}

template <class P>
constexpr bool has_sound_facts() {
  const core::NetworkFacts& f = P::facts;
  return not f.credit.empty() and not f.licence.empty() and
         f.licence_url.starts_with("https://") and
         f.home_url.starts_with("https://") and
         not f.caution.value_or("x").empty();
}

/// Ids that no plain gauge network may take: a list of ids on the command line
/// is split at commas, and a file name and a URL have no place for the others.
template <class P>
constexpr bool refuses_what_no_id_is() {
  constexpr std::array<std::string_view, 5> never{"A,B", "A\nB", "A\x7F", "é",
                                                  "ABC,"};
  return std::ranges::none_of(never, accepts<P>) and
         not accepts<P>(std::string(81, 'A')) and
         not accepts<P>(std::string(81, '1'));
}

}  // namespace

TEST_CASE("the networks are listed once, each with its facts",
          "[core][networks][constexpr]") {
  STATIC_REQUIRE(core::all_unique<core::EveryNetwork>);
  STATIC_REQUIRE(core::all_of_types(core::EveryNetwork{}, []<class P>() {
    return has_sound_facts<P>() and not core::station_types_of<P>().empty();
  }));
  // No two share a token.
  STATIC_REQUIRE(core::all_of_types(core::EveryNetwork{}, []<class P>() {
    return not core::any_of_types(core::EveryNetwork{}, []<class Q>() {
      return not std::same_as<P, Q> and P::source == Q::source;
    });
  }));
}

TEST_CASE("only what is built is served", "[core][networks][constexpr]") {
  STATIC_REQUIRE(core::all_of_types(core::EveryNetwork{}, []<class P>() {
    return core::listed_in<P, core::Networks> == P::built;
  }));
  STATIC_REQUIRE(core::listed_in<provider::Coops, core::Networks>);
  STATIC_REQUIRE(core::listed_in<provider::Usgs, core::Networks>);
  STATIC_REQUIRE(core::listed_in<provider::Ndbc, core::Networks>);
  STATIC_REQUIRE(not core::PlainGauge<provider::Coops>);
  STATIC_REQUIRE(not core::PlainGauge<provider::Harmonics>);
  // A source that is no network is served always.
  STATIC_REQUIRE(core::is_served(core::DataSource::harmonics));
  STATIC_REQUIRE(core::is_served(core::DataSource::user));
  STATIC_REQUIRE(core::all_of_types(core::EveryNetwork{}, []<class P>() {
    return core::is_served(P::source) == P::built;
  }));
}

TEST_CASE("a plain gauge's id can be in a list, a URL and a file name",
          "[core][networks][constexpr]") {
  STATIC_REQUIRE(core::all_of_types(core::EveryNetwork{}, []<class P>() {
    if constexpr (core::PlainGauge<P>) {
      return refuses_what_no_id_is<P>();
    }
    return true;
  }));
}

TEST_CASE("each network has its rule for ids", "[core][networks][constexpr]") {
  STATIC_REQUIRE(accepts<provider::Kartverket>(" bgo "));
  STATIC_REQUIRE(not accepts<provider::Kartverket>("BG1"));
  STATIC_REQUIRE(not accepts<provider::Kartverket>("BGOO"));
  STATIC_REQUIRE(
      accepts<provider::Pegelonline>("593647AA-9fea-43ec-a7d6-6476a76ae868"));
  STATIC_REQUIRE(not accepts<provider::Pegelonline>(
      "593647aa9fea-43ec-a7d6-6476a76ae8680"));
  STATIC_REQUIRE(accepts<provider::UkEa>("SU37/63"));
  STATIC_REQUIRE(accepts<provider::UkEa>("E 123.4"));
  STATIC_REQUIRE(not accepts<provider::UkEa>("1234567890123456789"));
  STATIC_REQUIRE(accepts<provider::Eccc>("01AD004"));
  STATIC_REQUIRE(accepts<provider::Eccc>("08hdx05"));
  STATIC_REQUIRE(not accepts<provider::Eccc>("1AAD004"));
  STATIC_REQUIRE(accepts<provider::JmaTides>("TK"));
  STATIC_REQUIRE(accepts<provider::JmaTides>("B3"));
  STATIC_REQUIRE(not accepts<provider::JmaTides>("3B"));
  STATIC_REQUIRE(accepts<provider::Ioos>("ism-secoora-some_gauge"));
  STATIC_REQUIRE(not accepts<provider::Ioos>("Upper"));
  STATIC_REQUIRE(accepts<provider::Geonet>("AUCT"));
  STATIC_REQUIRE(not accepts<provider::Geonet>("AUC1"));
  STATIC_REQUIRE(accepts<provider::QldRivers>("143001C"));
  STATIC_REQUIRE(not accepts<provider::QldRivers>("1430010"));
  STATIC_REQUIRE(accepts<provider::QldTides>("Mooloolaba"));
  STATIC_REQUIRE(accepts<provider::VicRivers>("405200"));
  STATIC_REQUIRE(not accepts<provider::VicRivers>("40520A"));
  STATIC_REQUIRE(accepts<provider::SaWater>("A5030502"));
  STATIC_REQUIRE(not accepts<provider::SaWater>("A503050200"));
}
