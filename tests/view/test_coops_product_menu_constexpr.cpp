// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The CO-OPS product menu against core::offered
// (mov/view/coops_menus.hpp).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <initializer_list>
#include <string_view>
#include <vector>

#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/view/coops_menus.hpp"

namespace core = mov::core;
namespace cc = mov::core::coops;
namespace view = mov::view;

namespace {

using Caps = core::Capabilities<core::provider::Coops>;

constexpr Caps gauge() {
  Caps c{};
  c.observed = cc::ObservedSet{cc::Observed::six_minute, cc::Observed::hourly,
                               cc::Observed::one_minute};
  c.predictions = cc::Predictions::any_interval;
  return c;
}
constexpr Caps met_only() {
  Caps c{};
  c.met = cc::MetSet{cc::Met::wind, cc::Met::air_pressure};
  return c;
}
constexpr Caps air_gap() {
  Caps c{};
  c.air_gap = true;
  c.predictions = cc::Predictions::any_interval;
  return c;
}
constexpr Caps harmonic() {
  Caps c{};
  c.predictions = cc::Predictions::any_interval;
  return c;
}
constexpr Caps subordinate() {
  Caps c{};
  c.predictions = cc::Predictions::hilo_only;
  return c;
}

/// The labels of the rows the station offers.
constexpr std::vector<std::string_view> labels(const Caps& caps) {
  std::vector<std::string_view> out;
  for (const view::CoopsProductRow& row : view::offered_rows(caps)) {
    out.push_back(row.label);
  }
  return out;
}

constexpr bool labels_are(const Caps& caps,
                          std::initializer_list<std::string_view> expected) {
  return std::ranges::equal(labels(caps), expected);
}

/// The rows offered are exactly those core::offered accepts at every datum
/// the station serves, and the station's default product is one of them.
constexpr bool menu_agrees_with_offered(const Caps& caps) {
  const auto rows = view::offered_rows(caps);
  const bool exact = std::ranges::all_of(
      view::coops_product_menu, [&](const view::CoopsProductRow& row) {
        const bool listed = std::ranges::contains(rows, row);
        return std::ranges::all_of(cc::every_datum, [&](cc::Datum d) {
          return not core::serves(caps, d) or
                 core::offered(caps, cc::product_of(row.choice, d))
                         .has_value() == listed;
        });
      });
  const auto choice = cc::default_product(caps);
  const bool has_default =
      not choice or
      std::ranges::contains(rows, *choice, &view::CoopsProductRow::choice);
  return exact and has_default and
         rows.empty() == core::station_types(caps).empty();
}

}  // namespace

TEST_CASE("the CO-OPS menu offers what the station offers", "[view][menu]") {
  STATIC_REQUIRE(labels_are(
      gauge(), {"Water level", "Water level, hourly", "Observed only, 6 min",
                "Observed only, hourly", "Observed only, 1 min",
                "Predicted only, 6 min", "Predicted only, hourly"}));
  STATIC_REQUIRE(labels_are(met_only(), {"Wind", "Air pressure"}));
  STATIC_REQUIRE(labels_are(air_gap(), {"Predicted only, 6 min",
                                        "Predicted only, hourly", "Air gap"}));
  STATIC_REQUIRE(labels_are(
      harmonic(), {"Predicted only, 6 min", "Predicted only, hourly"}));
  STATIC_REQUIRE(labels_are(subordinate(), {}));
  STATIC_REQUIRE(labels_are(Caps{}, {}));
}

TEST_CASE("the CO-OPS menu agrees with core::offered", "[view][menu]") {
  STATIC_REQUIRE(menu_agrees_with_offered(gauge()));
  STATIC_REQUIRE(menu_agrees_with_offered(met_only()));
  STATIC_REQUIRE(menu_agrees_with_offered(air_gap()));
  STATIC_REQUIRE(menu_agrees_with_offered(harmonic()));
  STATIC_REQUIRE(menu_agrees_with_offered(subordinate()));
  STATIC_REQUIRE(menu_agrees_with_offered(Caps{}));
  // A gauge with one series, its datums listed, and every met sensor.
  STATIC_REQUIRE(menu_agrees_with_offered([] {
    Caps c = met_only();
    c.observed = cc::ObservedSet{cc::Observed::hourly};
    c.datums_offered = cc::DatumSet{cc::Datum::mllw, cc::Datum::navd88};
    for (const cc::Met m : cc::every_met) {
      c.met.insert(m);
    }
    return c;
  }()));
}

TEST_CASE(
    "the CO-OPS menu's groups: water level, meteorological, "
    "oceanographic",
    "[view][menu]") {
  STATIC_REQUIRE(view::groups_contiguous(view::coops_product_menu,
                                         &view::CoopsProductRow::group));
  STATIC_REQUIRE(view::coops_product_menu.front().group == "Water level");
  STATIC_REQUIRE(view::coops_product_menu[7].label == "Air gap");
  STATIC_REQUIRE(view::coops_product_menu[7].group == "Water level");
  STATIC_REQUIRE(view::coops_product_menu[8].group == "Meteorological");
  STATIC_REQUIRE(view::coops_product_menu.back().label == "Salinity");
  STATIC_REQUIRE(view::coops_product_menu.back().group == "Oceanographic");
}
