// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Query tab's state (mov/view/query_state.hpp): the choice a selected
// station starts at, per provider and station type; relisting under a new
// CO-OPS catalog; adopting a USGS site's series; each edit's effect; the
// menus as labels; the Custom range; and the request the state makes
// (docs/gui-design.md sections 4.2, 4.3 and 4.7).

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/windows.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/usgs_sites.hpp"
#include "mov/view/display.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/range_preset.hpp"
#include "mov/view/station_ref.hpp"
#include "view_test_support.hpp"

namespace core = mov::core;
namespace cc = mov::core::coops;
namespace cu = mov::core::usgs;
namespace view = mov::view;
namespace io = mov::io;

using mov::test::usgs::by;
using mov::test::usgs::site;
using mov::test::usgs::site_id;
using mov::test::view::catalog_from_text;
using mov::test::view::Coops;
using mov::test::view::Ndbc;
using mov::test::view::Usgs;
using view::EditEffect;
using view::QueryState;
using view::StationQuery;

namespace {

template <class P>
core::StationId<P> id(std::string_view text) {
  auto s = core::StationId<P>::make(text);
  REQUIRE(s.has_value());
  return *std::move(s);
}

template <class P>
view::StationRef ref(std::string_view text) {
  return view::CatalogRef<P>{.id = id<P>(text)};
}

/// Pensacola (a gauge with met sensors, predictions and every tidal
/// datum), East Sabine Lake (predictions only, with a table), Buffalo
/// (Great Lakes: IGLD85), and the air-gap station of mov/test/catalogs.hpp.
io::CoopsCatalog coops_catalog() {
  return catalog_from_text<Coops>(mov::test::catalog_text(
      "noaa_coops",
      R"({"id":"8729840","name":"Pensacola","lon":-87.2112,"lat":30.4044,"coops":{"observed":["six_minute","one_minute","hourly"],"met":["air_temperature","wind"],"predictions":"any_interval","datums_offered":["MHHW","MHW","MTL","MSL","MLW","MLLW","NAVD88","STND"],"datums":{"MHHW":0.195,"MHW":0.186,"MTL":0.003,"MLW":-0.179,"MLLW":-0.188,"NAVD88":-0.09,"STND":-2.757}}},
{"id":"8769858","name":"East Sabine Lake","lon":-93.8621,"lat":29.8127,"coops":{"predictions":"any_interval","datums_offered":["MHHW","MSL","MLLW","STND"],"datums":{"MHHW":0.121,"MLLW":-0.147,"STND":-9.316}}},
{"id":"9063020","name":"Buffalo","lon":-78.89047,"lat":42.877445,"coops":{"observed":["six_minute","hourly"],"met":["air_temperature","wind"],"datums_offered":["IGLD85"]}},
{"id":"8517986","name":"Air gap","lon":-74.044831,"lat":40.606224,"coops":{"air_gap":true}})"));
}

/// The same stations a refresh later: Pensacola lost its predictions and
/// NAVD88, the air-gap station is gone.
io::CoopsCatalog refreshed_catalog() {
  return catalog_from_text<Coops>(mov::test::catalog_text(
      "noaa_coops",
      R"({"id":"8729840","name":"Pensacola","lon":-87.2112,"lat":30.4044,"coops":{"observed":["six_minute","one_minute","hourly"],"met":["air_temperature","wind"],"datums_offered":["MHHW","MSL","MLLW","STND"],"datums":{"MHHW":0.195,"MLLW":-0.188,"STND":-2.757}}},
{"id":"9063020","name":"Buffalo","lon":-78.89047,"lat":42.877445,"coops":{"observed":["six_minute","hourly"],"met":["air_temperature","wind"],"datums_offered":["IGLD85"]}})"));
}

StationQuery start(const view::StationRef& r, const io::CoopsCatalog* c) {
  return view::start_query(r, c);
}

const view::CoopsQuery& coops_of(const StationQuery& s) {
  const auto* q = std::get_if<view::CoopsQuery>(&s);
  REQUIRE(q != nullptr);
  return *q;
}

/// A label's row in a menu.
std::size_t row_of(const view::MenuLabels& menu, std::string_view label) {
  for (std::size_t i = 0; i < menu.labels.size(); ++i) {
    if (menu.labels[i] == label) {
      return i;
    }
  }
  FAIL("no row " << label);
  return menu.labels.size();
}

/// The label of the chosen row; "" for none.
std::string chosen_label(const view::MenuLabels& menu) {
  return menu.chosen ? menu.labels.at(*menu.chosen) : std::string{};
}

/// 2026-12-18T12:34:56.789Z
const core::Time now =
    core::Time{std::chrono::sys_days{std::chrono::year{2026} / 12 / 18}} +
    std::chrono::hours{12} + std::chrono::minutes{34} +
    std::chrono::seconds{56} + std::chrono::milliseconds{789};
/// now, floored to the minute.
const core::Time now_floored =
    now - std::chrono::seconds{56} - std::chrono::milliseconds{789};

core::TimeRange last(std::chrono::milliseconds span) {
  return *core::TimeRange::make(now_floored - span, now_floored);
}

/// An adopted USGS state for `station` with the river's series.
cu::SiteSeries river() {
  return site({{.id = 'a', .code = "00060"},
               {.id = 'b', .code = "00065"},
               {.id = 'c', .code = "00010"}});
}

}  // namespace

TEST_CASE("a new session's state", "[view][query]") {
  const QueryState state;
  CHECK(state.range == view::range_of(view::RangePreset::last_24_hours));
  CHECK(state.station == StationQuery{view::NoStation{}});
  CHECK(state.display == view::DisplayChoice{});
  CHECK(std::holds_alternative<view::NothingToFetch>(
      view::edited_request(state, now)));
}

TEST_CASE("each CO-OPS station type starts at its defaults",
          "[view][query][coops]") {
  const io::CoopsCatalog catalog = coops_catalog();
  const auto starts_at = [&](std::string_view station, std::string_view product,
                             std::string_view datum) {
    INFO(station);
    const StationQuery s = start(ref<Coops>(station), &catalog);
    CHECK(chosen_label(view::product_menu(s)) == product);
    CHECK(chosen_label(view::datum_menu(s)) == datum);
  };
  // A gauge: observed against predicted at MLLW.
  starts_at("8729840", "Observed vs predicted, 6 min", "MLLW");
  // A prediction-only station: predictions, MLLW from its table.
  starts_at("8769858", "Predicted water level, 6 min", "MLLW");
  // A Great Lakes gauge without predictions: observed, at IGLD85.
  starts_at("9063020", "Observed water level, 6 min", "IGLD85");
  // An air-gap station: air gap; the datum (MSL alone) does not apply.
  starts_at("8517986", "Air gap", "MSL");
  CHECK_FALSE(view::datum_applies(start(ref<Coops>("8517986"), &catalog)));
  CHECK(view::datum_applies(start(ref<Coops>("8729840"), &catalog)));

  const view::MenuLabels datums =
      view::datum_menu(start(ref<Coops>("8729840"), &catalog));
  CHECK(datums.labels == std::vector<std::string>{"MHHW", "MHW", "MTL", "MSL",
                                                  "MLW", "MLLW", "NAVD88",
                                                  "STND"});
  CHECK(datums.details.at(6) == "North American Vertical Datum of 1988");
}

TEST_CASE("a CO-OPS station no catalog lists has no menus",
          "[view][query][coops]") {
  const io::CoopsCatalog catalog = coops_catalog();
  for (const io::CoopsCatalog* c :
       {static_cast<const io::CoopsCatalog*>(nullptr), &catalog}) {
    const StationQuery s = start(ref<Coops>("1234567"), c);
    CHECK(s ==
          StationQuery{view::CoopsUnlisted{.station = id<Coops>("1234567")}});
    CHECK(view::product_menu(s) == view::MenuLabels{});
    CHECK(view::datum_menu(s) == view::MenuLabels{});
    QueryState state{.station = s};
    CHECK(view::choose_product(state, 0) == EditEffect::no_such_row);
    CHECK(view::choose_datum(state, 0) == EditEffect::no_such_row);
    CHECK(view::edited_request(state, now) ==
          view::EditedRequest{
              view::CoopsUnlisted{.station = id<Coops>("1234567")}});
  }
}

TEST_CASE("USGS, NDBC and project stations start without a CO-OPS catalog",
          "[view][query]") {
  const StationQuery usgs = start(ref<Usgs>("USGS-07374000"), nullptr);
  CHECK(usgs ==
        StationQuery{view::UsgsQuery{.station = site_id("USGS-07374000"),
                                     .series = std::nullopt}});
  CHECK(view::series_pending(usgs));
  CHECK(view::product_menu(usgs) == view::MenuLabels{});

  const StationQuery ndbc = start(ref<Ndbc>("42040"), nullptr);
  CHECK(ndbc == StationQuery{view::NdbcQuery{.station = id<Ndbc>("42040"),
                                             .column = std::nullopt}});
  CHECK_FALSE(view::series_pending(ndbc));
  const view::MenuLabels columns = view::product_menu(ndbc);
  CHECK(columns.labels.size() == view::ndbc_column_menu.size());
  CHECK(columns.labels.front() == "Wind speed");
  CHECK_FALSE(columns.chosen.has_value());  // the result's default column
  CHECK(view::datum_menu(ndbc) == view::MenuLabels{});
  CHECK_FALSE(view::datum_applies(ndbc));

  const view::ProjectStationRef project{.layer = view::LayerId{3},
                                        .station = 7};
  const StationQuery own =
      view::start_query(view::StationRef{project}, nullptr);
  CHECK(own == StationQuery{view::ProjectStation{.ref = project}});
  CHECK(view::product_menu(own) == view::MenuLabels{});
  CHECK(view::edited_request(QueryState{.station = own}, now) ==
        view::EditedRequest{view::NothingToFetch{}});

  CHECK(view::start_query(std::nullopt, nullptr) ==
        StationQuery{view::NoStation{}});
}

TEST_CASE("a new CO-OPS catalog relists the CO-OPS choice",
          "[view][query][coops]") {
  const io::CoopsCatalog first = coops_catalog();
  const io::CoopsCatalog second = refreshed_catalog();

  SECTION("the choice is kept where the new entry offers it") {
    QueryState state{.station = start(ref<Coops>("8729840"), &first)};
    const view::MenuLabels datums = view::datum_menu(state.station);
    REQUIRE(view::choose_datum(state, row_of(datums, "MHHW")) ==
            EditEffect::request_edited);
    const StationQuery relisted = view::relist(state.station, second);
    // Predictions are gone: the default product (observed) at MHHW, kept.
    CHECK(chosen_label(view::product_menu(relisted)) ==
          "Observed water level, 6 min");
    CHECK(chosen_label(view::datum_menu(relisted)) == "MHHW");
    CHECK(coops_of(relisted).caps() == second.find(id<Coops>("8729840"))->caps);
  }
  SECTION("a station the new catalog drops is unlisted") {
    const StationQuery gone =
        view::relist(start(ref<Coops>("8517986"), &first), second);
    CHECK(gone ==
          StationQuery{view::CoopsUnlisted{.station = id<Coops>("8517986")}});
  }
  SECTION("an unlisted station is listed once a catalog has it") {
    const StationQuery listed =
        view::relist(start(ref<Coops>("8729840"), nullptr), first);
    CHECK(listed == start(ref<Coops>("8729840"), &first));
  }
  SECTION("every other choice is left as it is") {
    for (const StationQuery& other :
         {StationQuery{view::NoStation{}}, start(ref<Ndbc>("42040"), nullptr),
          start(ref<Usgs>("USGS-07374000"), nullptr)}) {
      CHECK(view::relist(other, second) == other);
    }
  }
}

TEST_CASE("a USGS site's series are adopted for that site only",
          "[view][query][usgs]") {
  const StationQuery waiting = start(ref<Usgs>("USGS-07374000"), nullptr);
  const auto adopted = view::adopt_series(waiting, site_id("USGS-07374000"),
                                          river(), by("00065"));
  REQUIRE(adopted.has_value());
  CHECK_FALSE(view::series_pending(*adopted));
  const view::MenuLabels menu = view::product_menu(*adopted);
  // 00065, then 00060 (the map's parameters), then 00010.
  CHECK(menu.labels == std::vector<std::string>{
                           "name of 00065", "name of 00060", "name of 00010"});
  CHECK(menu.details == std::vector<std::string>(3));
  CHECK(menu.chosen == std::size_t{0});

  // Another site, or a station of another provider: not adopted.
  CHECK_FALSE(view::adopt_series(waiting, site_id("USGS-01646500"), river(),
                                 by("00065"))
                  .has_value());
  CHECK_FALSE(view::adopt_series(start(ref<Ndbc>("42040"), nullptr),
                                 site_id("USGS-07374000"), river(), by("00065"))
                  .has_value());
  // Adopted again (a later fetch): the new series replace the menu.
  const auto again = view::adopt_series(*adopted, site_id("USGS-07374000"),
                                        river(), by("00060"));
  REQUIRE(again.has_value());
  CHECK(view::product_menu(*again).chosen == std::size_t{1});
}

TEST_CASE("the edits and their effects", "[view][query]") {
  const io::CoopsCatalog catalog = coops_catalog();
  QueryState state{.station = start(ref<Coops>("8729840"), &catalog)};

  SECTION("range rows: the presets and Custom") {
    CHECK(view::choose_range_row(state, 0, now) == EditEffect::unchanged);
    CHECK(view::choose_range_row(state, 2, now) == EditEffect::request_edited);
    CHECK(state.range == view::range_of(view::RangePreset::last_5_days));
    // Custom fixes the range the preset covers now.
    CHECK(view::choose_range_row(state, view::custom_range_row, now) ==
          EditEffect::request_edited);
    CHECK(state.range ==
          core::QueryRange{core::Between{.range = last(std::chrono::days{5})}});
    CHECK(view::choose_range_row(state, view::custom_range_row, now) ==
          EditEffect::unchanged);
    CHECK(view::choose_range_row(state, view::custom_range_row + 1, now) ==
          EditEffect::no_such_row);
    CHECK(view::range_row(state.range) == view::custom_range_row);
  }
  SECTION("a Latest that does not fit at now cannot become Custom") {
    const core::Time far{std::chrono::milliseconds{core::max_abs_time_ms}};
    CHECK(view::choose_range_row(state, view::custom_range_row,
                                 far + std::chrono::minutes{2}) ==
          EditEffect::no_such_row);
    CHECK(state.range == view::default_range);
  }
  SECTION("set_range") {
    const core::QueryRange custom =
        core::Between{.range = last(std::chrono::hours{2})};
    CHECK(view::set_range(state, custom) == EditEffect::request_edited);
    CHECK(view::set_range(state, custom) == EditEffect::unchanged);
  }
  SECTION("a CO-OPS product and datum are request edits") {
    const view::MenuLabels products = view::product_menu(state.station);
    CHECK(view::choose_product(state, row_of(products, "Wind")) ==
          EditEffect::request_edited);
    CHECK(view::choose_product(state, row_of(products, "Wind")) ==
          EditEffect::unchanged);
    CHECK(view::choose_product(state, products.labels.size()) ==
          EditEffect::no_such_row);
    CHECK_FALSE(view::datum_applies(state.station));
    CHECK(view::choose_datum(state, 0) == EditEffect::request_edited);
    CHECK(view::choose_datum(state, 99) == EditEffect::no_such_row);
  }
  SECTION("units and zone are display changes") {
    CHECK(view::set_units(state, core::UnitSystem::english) ==
          EditEffect::display_changed);
    CHECK(view::set_units(state, core::UnitSystem::english) ==
          EditEffect::unchanged);
    const auto utc = view::ZoneId::make("UTC");
    REQUIRE(utc.has_value());
    CHECK(view::set_zone(state, *utc) == EditEffect::display_changed);
    CHECK(view::set_zone(state, *utc) == EditEffect::unchanged);
    CHECK(
        state.display ==
        view::DisplayChoice{.units = core::UnitSystem::english, .zone = *utc});
  }
  SECTION("an NDBC column is a display change") {
    state.station = start(ref<Ndbc>("42040"), nullptr);
    CHECK(view::choose_product(state, 1) == EditEffect::display_changed);
    CHECK(std::get<view::NdbcQuery>(state.station).column ==
          core::Quantity::wave_height);
    CHECK(view::product_menu(state.station).chosen == std::size_t{1});
    CHECK(view::choose_product(state, 1) == EditEffect::unchanged);
    CHECK(view::choose_product(state, view::ndbc_column_menu.size()) ==
          EditEffect::no_such_row);
    CHECK(view::choose_datum(state, 0) == EditEffect::no_such_row);
  }
  SECTION("a USGS series is a request edit once the series are known") {
    state.station = start(ref<Usgs>("USGS-07374000"), nullptr);
    CHECK(view::choose_product(state, 0) == EditEffect::no_such_row);
    state.station = *view::adopt_series(state.station, site_id("USGS-07374000"),
                                        river(), std::nullopt);
    CHECK_FALSE(view::product_menu(state.station).chosen.has_value());
    CHECK(view::choose_product(state, 2) == EditEffect::request_edited);
    CHECK(view::product_menu(state.station).chosen == std::size_t{2});
  }
  SECTION("nothing selected: no menu") {
    state.station = view::NoStation{};
    CHECK(view::choose_product(state, 0) == EditEffect::no_such_row);
    CHECK_FALSE(view::series_pending(state.station));
  }
}

TEST_CASE("the Custom range from the date fields", "[view][query]") {
  const auto range = view::custom_range(1'000, 61'000);
  REQUIRE(range.has_value());
  CHECK(range->range.begin().time_since_epoch().count() == 1'000);
  CHECK(range->range.end().time_since_epoch().count() == 61'000);
  CHECK(view::custom_range(5, 5) ==
        std::unexpected{view::CustomRangeError::empty_or_inverted});
  CHECK(view::custom_range(6, 5) ==
        std::unexpected{view::CustomRangeError::empty_or_inverted});
  CHECK(view::custom_range(0, core::max_abs_time_ms + 1) ==
        std::unexpected{view::CustomRangeError::out_of_bounds});
  CHECK(view::custom_range(-core::max_abs_time_ms - 1, 0) ==
        std::unexpected{view::CustomRangeError::out_of_bounds});
  CHECK(view::custom_range(-core::max_abs_time_ms, core::max_abs_time_ms)
            .has_value());
}

TEST_CASE("the request the state makes", "[view][query]") {
  const io::CoopsCatalog catalog = coops_catalog();
  const core::TimeRange day = last(std::chrono::hours{24});

  SECTION("CO-OPS: its product at its datum") {
    const QueryState state{.station = start(ref<Coops>("8729840"), &catalog)};
    CHECK(
        view::edited_request(state, now) ==
        view::EditedRequest{core::ProviderRequest{cc::Request{
            .station = id<Coops>("8729840"),
            .range = day,
            .product = cc::WaterLevel{
                .kind =
                    cc::ObservedVsPredicted{.grid = cc::PairedGrid::six_minute},
                .datum = cc::Datum::mllw}}}});
  }
  SECTION("NDBC: standard met, whatever the column") {
    QueryState state{.station = start(ref<Ndbc>("42040"), nullptr)};
    REQUIRE(view::choose_product(state, 3) == EditEffect::display_changed);
    CHECK(view::edited_request(state, now) ==
          view::EditedRequest{core::ProviderRequest{
              core::ndbc::StdMet{.station = id<Ndbc>("42040"), .range = day}}});
  }
  SECTION("USGS: the series first, then the chosen series") {
    QueryState state{.station = start(ref<Usgs>("USGS-07374000"), nullptr)};
    CHECK(view::edited_request(state, now) ==
          view::EditedRequest{
              view::SeriesFirst{.station = site_id("USGS-07374000")}});
    state.station = *view::adopt_series(state.station, site_id("USGS-07374000"),
                                        river(), by("00065"));
    CHECK(view::edited_request(state, now) ==
          view::EditedRequest{core::ProviderRequest{
              cu::Request{cu::Continuous{.station = site_id("USGS-07374000"),
                                         .series = by("00065"),
                                         .range = day}}}});
  }
  SECTION("USGS with nothing chosen: not offered, never sent") {
    QueryState state{.station = start(ref<Usgs>("USGS-07374000"), nullptr)};
    state.station = *view::adopt_series(state.station, site_id("USGS-07374000"),
                                        river(), std::nullopt);
    CHECK(view::edited_request(state, now) ==
          view::EditedRequest{core::QueryProblem{cu::NotOffered::parameter}});
  }
  SECTION("a range that does not fit is a problem of every provider") {
    const core::Time far{std::chrono::milliseconds{core::max_abs_time_ms}};
    const core::Time later = far + std::chrono::minutes{2};
    for (const StationQuery& station : {start(ref<Coops>("8729840"), &catalog),
                                        start(ref<Ndbc>("42040"), nullptr)}) {
      CHECK(view::edited_request(QueryState{.station = station}, later) ==
            view::EditedRequest{core::QueryProblem{core::RangeOutOfBounds{}}});
    }
    QueryState usgs{.station = start(ref<Usgs>("USGS-07374000"), nullptr)};
    usgs.station = *view::adopt_series(usgs.station, site_id("USGS-07374000"),
                                       river(), by("00060"));
    CHECK(view::edited_request(usgs, later) ==
          view::EditedRequest{core::QueryProblem{core::RangeOutOfBounds{}}});
  }
}
