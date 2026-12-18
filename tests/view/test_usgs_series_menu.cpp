// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Query tab's USGS series menu (mov/view/usgs_series_menu.hpp): its
// rows from the site's series, and the chosen row after adoption.

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <optional>
#include <ranges>
#include <string>
#include <vector>

#include "mov/core/provider/usgs.hpp"
#include "mov/core/to_vector.hpp"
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
  const auto rows = view::usgs_series_rows(river());
  // 62620, then 00065 (main sensor before the sublocation), 00060; the
  // others by code. The daily mean has no row.
  CHECK(series_of(rows) == std::vector{by("62620"), by("00065"),
                                       by("00065", "Tailwater"), by("00060"),
                                       by("00010"), by("00095")});
  CHECK(rows[0].label == "name of 62620");
  CHECK(rows[0].detail == "Primary");
  CHECK(rows[1].label == "Gage height, ft");
  CHECK(rows[1].detail.empty());
  CHECK(rows[2].detail == "Tailwater · Lock 3");
  CHECK(rows[3].label == "Discharge, ft^3/s");
}

TEST_CASE("a sublocation without a description is its detail",
          "[view][query][usgs]") {
  const auto rows = view::usgs_series_rows(
      site({{.id = 'a', .code = "00065", .where = "Headwater"}}));
  REQUIRE(rows.size() == 1);
  CHECK(rows[0].detail == "Headwater");
}

TEST_CASE("a site without continuous series has an empty menu",
          "[view][query][usgs]") {
  CHECK(view::usgs_series_rows(site({})).empty());
  CHECK(view::usgs_series_rows(site({{.id = 'a',
                                      .code = "00060",
                                      .statistic = cu::StatisticId::mean()}}))
            .empty());
}

TEST_CASE("an adopted menu has the fetch's series chosen",
          "[view][query][usgs]") {
  UsgsSeriesMenu menu =
      UsgsSeriesMenu::adopt(river(), by("00065", "Tailwater"));
  CHECK(menu.site() == river());
  CHECK(menu.rows().size() == 6);
  CHECK(menu.index() == std::size_t{2});
  CHECK(menu.chosen() == by("00065", "Tailwater"));

  CHECK(menu.choose(3) == EditEffect::request_edited);
  CHECK(menu.chosen() == by("00060"));
  CHECK(menu.choose(3) == EditEffect::unchanged);
  CHECK(menu.choose(6) == EditEffect::no_such_row);
  CHECK(menu.index() == std::size_t{3});
}

TEST_CASE("an adopted menu without a chosen series chooses nothing",
          "[view][query][usgs]") {
  // The fetch found nothing to ask, or named a series the site lacks.
  for (const auto& chosen :
       {std::optional<cu::ByParameter>{}, std::optional{by("99999")}}) {
    UsgsSeriesMenu menu = UsgsSeriesMenu::adopt(river(), chosen);
    CHECK_FALSE(menu.index().has_value());
    CHECK_FALSE(menu.chosen().has_value());
    CHECK(menu.choose(0) == EditEffect::request_edited);
    CHECK(menu.chosen() == by("62620"));
  }
  // An empty menu has nothing to choose.
  UsgsSeriesMenu empty = UsgsSeriesMenu::adopt(site({}), std::nullopt);
  CHECK(empty.rows().empty());
  CHECK(empty.choose(0) == EditEffect::no_such_row);
}
