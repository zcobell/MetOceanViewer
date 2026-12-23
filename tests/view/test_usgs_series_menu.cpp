// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Details bar's USGS series menu (mov/view/usgs_series_menu.hpp): its
// rows from the site's series, in groups, the dormant ones last, and the
// chosen row after adoption.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <optional>
#include <ranges>
#include <string>
#include <vector>

#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/test/usgs_sites.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/usgs_series_menu.hpp"

namespace view = mov::view;
namespace cu = mov::core::usgs;

using mov::test::usgs::by;
using mov::test::usgs::site;
using view::EditEffect;
using view::UsgsSeriesMenu;

namespace {

/// The day the menus are made.
constexpr std::chrono::sys_days today{std::chrono::year{2026} /
                                      std::chrono::December / 22};

std::vector<cu::ByParameter> series_of(
    const std::vector<view::UsgsSeriesRow>& rows) {
  return mov::core::to_vector(
      rows | std::views::transform(&view::UsgsSeriesRow::series));
}

/// A tidal river site: gage height at two sublocations, discharge, water
/// temperature, conductance and a daily mean of discharge.
cu::SiteSeries river() {
  return site(
      {{.id = 'a', .code = "00060", .name = "Discharge, ft^3/s"},
       {.id = 'b',
        .code = "00065",
        .where = "Tailwater",
        .description = "Lock 3"},
       {.id = 'c', .code = "00065", .name = "Gage height, ft"},
       {.id = 'd', .code = "00010"},
       {.id = 'e', .code = "00095"},
       {.id = 'f', .code = "00060", .statistic = cu::StatisticId::mean()},
       {.id = '0', .code = "62620", .description = "Primary"}});
}

}  // namespace

TEST_CASE("the series menu lists the map's parameters first",
          "[view][query][usgs]") {
  const auto rows = view::usgs_series_rows(river(), today);
  // Water level and flow: 62620, then 00065 (main sensor before the
  // sublocation), 00060; then water quality by code. The daily mean has no
  // row.
  CHECK(series_of(rows) == std::vector{by("62620"), by("00065"),
                                       by("00065", "Tailwater"), by("00060"),
                                       by("00010"), by("00095")});
  CHECK(rows[0].label == "name of 62620");
  CHECK(rows[0].detail == "62620 · Primary");
  CHECK(rows[1].label == "Gage height, ft");
  CHECK(rows[1].detail == "00065");
  CHECK(rows[2].detail == "00065 · Tailwater · Lock 3");
  CHECK(rows[3].label == "Discharge, ft^3/s");
  CHECK(rows[3].group == view::usgs_flow_group);
  CHECK(rows[4].group == view::usgs_quality_group);
  CHECK(rows[5].group == view::usgs_quality_group);
  CHECK(std::ranges::none_of(rows, &view::UsgsSeriesRow::dormant));
}

TEST_CASE("a sublocation without a description is its detail",
          "[view][query][usgs]") {
  const auto rows = view::usgs_series_rows(
      site({{.id = 'a', .code = "00065", .where = "Headwater"}}), today);
  REQUIRE(rows.size() == 1);
  CHECK(rows[0].detail == "00065 · Headwater");
}

TEST_CASE("a site without continuous series has an empty menu",
          "[view][query][usgs]") {
  CHECK(view::usgs_series_rows(site({}), today).empty());
  CHECK(view::usgs_series_rows(site({{.id = 'a',
                                      .code = "00060",
                                      .statistic = cu::StatisticId::mean()}}),
                               today)
            .empty());
}

TEST_CASE("an adopted menu keeps the given series", "[view][query][usgs]") {
  UsgsSeriesMenu menu =
      UsgsSeriesMenu::adopt(river(), by("00065", "Tailwater"), today);
  CHECK(menu.site() == river());
  CHECK(menu.rows().size() == 6);
  CHECK(menu.chosen_row() == std::size_t{2});
  CHECK(menu.chosen_series() == by("00065", "Tailwater"));

  CHECK(menu.choose(3) == EditEffect::request_edited);
  CHECK(menu.chosen_series() == by("00060"));
  CHECK(menu.choose(3) == EditEffect::unchanged);
  CHECK(menu.choose(6) == EditEffect::no_such_row);
  CHECK(menu.chosen_row() == std::size_t{3});
}

TEST_CASE("an adopted menu chooses the default series otherwise",
          "[view][query][usgs]") {
  // Nothing to keep, or a series the site lacks: core's default series.
  for (const auto& keep :
       {std::optional<cu::ByParameter>{}, std::optional{by("99999")}}) {
    const UsgsSeriesMenu menu = UsgsSeriesMenu::adopt(river(), keep, today);
    CHECK(menu.chosen_series() == cu::default_series(river()));
    CHECK(menu.chosen_series() == by("62620"));
  }
  // None of the map's parameters: nothing chosen until the user chooses.
  UsgsSeriesMenu none = UsgsSeriesMenu::adopt(
      site({{.id = 'd', .code = "00010"}}), std::nullopt, today);
  CHECK_FALSE(none.chosen_row().has_value());
  CHECK_FALSE(none.chosen_series().has_value());
  CHECK(none.choose(0) == EditEffect::request_edited);
  CHECK(none.chosen_series() == by("00010"));
  // An empty menu has nothing to choose.
  UsgsSeriesMenu empty = UsgsSeriesMenu::adopt(site({}), std::nullopt, today);
  CHECK(empty.rows().empty());
  CHECK(empty.choose(0) == EditEffect::no_such_row);
}

TEST_CASE("a row names its code, unit and sublocation", "[view][query][usgs]") {
  // Two water temperature sensors told apart.
  const auto rows = view::usgs_series_rows(
      site({{.id = 'a',
             .code = "00010",
             .where = "LB",
             .unit = mov::core::TemperatureUnit::celsius},
            {.id = 'b',
             .code = "00010",
             .where = "MC 1.0 m",
             .unit = mov::core::TemperatureUnit::celsius}}),
      today);
  REQUIRE(rows.size() == 2);
  CHECK(rows[0].detail == "00010 · °C · LB");
  CHECK(rows[1].detail == "00010 · °C · MC 1.0 m");
}

TEST_CASE("the groups: flow, quality, weather, other", "[view][query][usgs]") {
  CHECK(view::usgs_group_of(mov::test::usgs::parameter("00060")) ==
        view::usgs_flow_group);
  CHECK(view::usgs_group_of(mov::test::usgs::parameter("63680")) ==
        view::usgs_quality_group);
  CHECK(view::usgs_group_of(mov::test::usgs::parameter("00045")) ==
        view::usgs_weather_group);
  CHECK(view::usgs_group_of(mov::test::usgs::parameter("99999")) ==
        view::usgs_other_group);
  CHECK(view::usgs_group_of(mov::test::usgs::parameter("00000")) ==
        view::usgs_other_group);
  const auto rows = view::usgs_series_rows(site({{.id = 'a', .code = "99999"},
                                                 {.id = 'b', .code = "00045"},
                                                 {.id = 'c', .code = "00010"},
                                                 {.id = 'd', .code = "00060"}}),
                                           today);
  CHECK(series_of(rows) ==
        std::vector{by("00060"), by("00010"), by("00045"), by("99999")});
}

TEST_CASE("a series with no data in 30 days goes last, in its own group",
          "[view][query][usgs]") {
  using std::chrono::days;
  const auto rows = view::usgs_series_rows(
      site({{.id = 'a', .code = "00060", .last = today - days{31}},
            {.id = 'b', .code = "00065", .last = today - days{30}},
            {.id = 'c', .code = "00010"}}),
      today);
  // 30 days ago is still current (decision 92); 31 is not.
  CHECK(series_of(rows) == std::vector{by("00065"), by("00010"), by("00060")});
  CHECK_FALSE(rows[0].dormant);
  CHECK(rows[2].dormant);
  CHECK(rows[2].group == view::usgs_dormant_group);
  // The menu still chooses by the defaults: the dormant discharge is not
  // gage height.
  const UsgsSeriesMenu menu = UsgsSeriesMenu::adopt(
      site({{.id = 'a', .code = "00060", .last = today - days{90}}}),
      std::nullopt, today);
  CHECK(menu.chosen_series() == by("00060"));
}
