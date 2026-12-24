// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Details bar's static menus at compile time: the CO-OPS datum menu
// against core::serves and in its groups, the NDBC columns in theirs with
// core's default order, the units, and the range menu's rows
// (docs/gui-design.md section 4.7).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <ranges>
#include <string_view>
#include <vector>

#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/windows.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/display.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/range_preset.hpp"

namespace core = mov::core;
namespace cc = mov::core::coops;
namespace view = mov::view;

namespace {

using Caps = core::Capabilities<core::provider::Coops>;

constexpr std::vector<std::string_view> datum_labels(const Caps& caps) {
  std::vector<std::string_view> out;
  for (const view::CoopsDatumRow& row : view::served_datum_rows(caps)) {
    out.push_back(row.label);
  }
  return out;
}

constexpr Caps gauge(cc::DatumSet listed) {
  Caps c{};
  c.observed = cc::ObservedSet{cc::Observed::six_minute};
  c.datums_offered = listed;
  return c;
}

constexpr Caps predictions(bool with_table, cc::DatumSet listed) {
  Caps c{};
  c.predictions = cc::Predictions::any_interval;
  if (with_table) {
    c.datums = core::DatumTable{};
  }
  c.datums_offered = listed;
  return c;
}

}  // namespace

TEST_CASE("the datum menu names every CO-OPS datum by its core token",
          "[view][query][coops]") {
  STATIC_REQUIRE(view::coops_datum_menu.size() == cc::every_datum.size());
  STATIC_REQUIRE(view::coops_datum_menu[0].label == "MHHW");
  STATIC_REQUIRE(view::coops_datum_menu[6].label == "NAVD88");
  STATIC_REQUIRE(view::coops_datum_menu[7].label == "STND");
  STATIC_REQUIRE(view::coops_datum_menu[8].label == "IGLD85");
  STATIC_REQUIRE(std::ranges::none_of(
      view::coops_datum_menu,
      [](const view::CoopsDatumRow& r) { return r.detail.empty(); }));
  // Tidal, high to low; then geodetic and station.
  STATIC_REQUIRE(view::coops_datum_menu[5].group == "Tidal");
  STATIC_REQUIRE(view::coops_datum_menu[6].group == "Geodetic and station");
  STATIC_REQUIRE(view::groups_contiguous(view::coops_datum_menu,
                                         &view::CoopsDatumRow::group));
}

TEST_CASE("the datum menu lists exactly the datums the station serves",
          "[view][query][coops]") {
  // A gauge: STND always, and what datums.json lists.
  STATIC_REQUIRE(datum_labels(gauge({})) ==
                 std::vector<std::string_view>{"STND"});
  STATIC_REQUIRE(
      datum_labels(
          gauge({cc::Datum::mllw, cc::Datum::igld85, cc::Datum::mhw})) ==
      std::vector<std::string_view>{"MHW", "MLLW", "STND", "IGLD85"});
  // Predictions only: MSL without a table (whatever is listed); the
  // listed ones with it.
  STATIC_REQUIRE(datum_labels(predictions(false, {cc::Datum::mllw})) ==
                 std::vector<std::string_view>{"MSL"});
  STATIC_REQUIRE(
      datum_labels(predictions(
          true, {cc::Datum::mllw, cc::Datum::msl, cc::Datum::stnd})) ==
      std::vector<std::string_view>{"MSL", "MLLW", "STND"});
  // Every datum row offered is one the station serves.
  STATIC_REQUIRE(std::ranges::all_of(
      view::served_datum_rows(gauge({cc::Datum::navd88})),
      [](const view::CoopsDatumRow& r) {
        return core::serves(gauge({cc::Datum::navd88}), r.datum);
      }));
}

TEST_CASE("the NDBC columns: wind, waves, air and water",
          "[view][query][ndbc]") {
  // Each of core's default columns has a row.
  STATIC_REQUIRE(std::ranges::all_of(
      core::ndbc::default_column_order, [](core::Quantity q) {
        return std::ranges::contains(view::ndbc_column_menu, q,
                                     &view::NdbcColumnRow::quantity);
      }));
  STATIC_REQUIRE(view::quantity_of(view::NdbcColumn::water_level) ==
                 mov::core::Quantity::water_level);
  STATIC_REQUIRE(view::ndbc_column_menu[0].label == "Wind speed");
  STATIC_REQUIRE(view::ndbc_column_menu[0].group == "Wind");
  STATIC_REQUIRE(view::ndbc_column_menu[3].label == "Wave height");
  STATIC_REQUIRE(view::ndbc_column_menu[3].group == "Waves");
  STATIC_REQUIRE(view::ndbc_column_menu[7].group == "Air");
  STATIC_REQUIRE(view::ndbc_column_menu[12].group == "Water");
  STATIC_REQUIRE(view::ndbc_column_menu.size() == 13);
  STATIC_REQUIRE(view::groups_contiguous(view::ndbc_column_menu,
                                         &view::NdbcColumnRow::group));
}

TEST_CASE("the units menu is metric, then English", "[view][query]") {
  STATIC_REQUIRE(view::unit_system_menu[0].system == core::UnitSystem::metric);
  STATIC_REQUIRE(view::unit_system_menu[0].label == "Metric");
  STATIC_REQUIRE(view::unit_system_menu[1].system == core::UnitSystem::english);
  STATIC_REQUIRE(view::unit_system_menu[1].label == "English");
}

TEST_CASE("the range menu: the presets, then Custom", "[view][query]") {
  STATIC_REQUIRE(view::custom_range_row == 4);
  STATIC_REQUIRE(view::custom_range_label == "Custom range");
  STATIC_REQUIRE(
      view::range_row(view::range_of(view::RangePreset::last_24_hours)) == 0);
  STATIC_REQUIRE(
      view::range_row(view::range_of(view::RangePreset::last_5_days)) == 2);
  STATIC_REQUIRE(
      view::range_row(view::range_of(view::RangePreset::last_30_days)) == 3);
  // Another span is no preset.
  STATIC_REQUIRE(view::range_row(core::Latest{
                     .span = core::WindowSpan::of<2, std::chrono::days>()}) ==
                 view::custom_range_row);
  constexpr core::Time t0{};
  constexpr core::Time t1{std::chrono::milliseconds{60'000}};
  STATIC_REQUIRE(
      view::range_row(core::Between{.range = *core::TimeRange::make(t0, t1)}) ==
      view::custom_range_row);
}
