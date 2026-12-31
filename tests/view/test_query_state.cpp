// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The query's state (mov/view/query_state.hpp): the choice a selected
// station starts at, per provider and station type; relisting under a new
// CO-OPS catalog; adopting a USGS site's series; each edit's effect; the
// menus as labels; the Custom range; and the request the state makes
// (docs/gui-design.md sections 4.2, 4.3 and 4.7).

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <initializer_list>
#include <optional>
#include <ranges>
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
#include "mov/core/to_vector.hpp"
#include "mov/core/windows.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/must.hpp"
#include "mov/test/usgs_sites.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/history_limit.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/menu_rows.hpp"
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
using view::RequestState;
using view::StationChoice;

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
/// (Great Lakes: IGLD85), the air-gap station of mov/test/catalogs.hpp,
/// and Panama City Beach (high and low predictions only: no product).
io::CoopsCatalog coops_catalog() {
  return catalog_from_text<Coops>(mov::test::catalog_text("noaa_coops", R"(
{"id": "8729840", "name": "Pensacola", "lon": -87.2112, "lat": 30.4044,
 "coops": {"observed": ["six_minute", "one_minute", "hourly"],
           "met": ["air_temperature", "wind"],
           "predictions": "any_interval",
           "datums_offered": ["MHHW", "MHW", "MTL", "MSL", "MLW", "MLLW",
                              "NAVD88", "STND"],
           "datums": {"MHHW": 0.195, "MHW": 0.186, "MTL": 0.003,
                      "MLW": -0.179, "MLLW": -0.188, "NAVD88": -0.09,
                      "STND": -2.757}}},
{"id": "8769858", "name": "East Sabine Lake", "lon": -93.8621, "lat": 29.8127,
 "coops": {"predictions": "any_interval",
           "datums_offered": ["MHHW", "MSL", "MLLW", "STND"],
           "datums": {"MHHW": 0.121, "MLLW": -0.147, "STND": -9.316}}},
{"id": "9063020", "name": "Buffalo", "lon": -78.89047, "lat": 42.877445,
 "coops": {"observed": ["six_minute", "hourly"],
           "met": ["air_temperature", "wind"],
           "datums_offered": ["IGLD85"]}},
{"id": "8517986", "name": "Air gap", "lon": -74.044831, "lat": 40.606224,
 "coops": {"air_gap": true}},
{"id": "8729210", "name": "Panama City Beach", "lon": -85.8783, "lat": 30.2133,
 "coops": {"predictions": "hilo_only"}})"));
}

/// The same stations a refresh later: Pensacola lost its predictions and
/// NAVD88, the air-gap station is gone.
io::CoopsCatalog refreshed_catalog() {
  return catalog_from_text<Coops>(mov::test::catalog_text("noaa_coops", R"(
{"id": "8729840", "name": "Pensacola", "lon": -87.2112, "lat": 30.4044,
 "coops": {"observed": ["six_minute", "one_minute", "hourly"],
           "met": ["air_temperature", "wind"],
           "datums_offered": ["MHHW", "MSL", "MLLW", "STND"],
           "datums": {"MHHW": 0.195, "MLLW": -0.188, "STND": -2.757}}},
{"id": "9063020", "name": "Buffalo", "lon": -78.89047, "lat": 42.877445,
 "coops": {"observed": ["six_minute", "hourly"],
           "met": ["air_temperature", "wind"],
           "datums_offered": ["IGLD85"]}})"));
}

const view::CoopsChoice& coops_of(const StationChoice& s) {
  const auto* q = std::get_if<view::CoopsChoice>(&s);
  REQUIRE(q != nullptr);
  return *q;
}

/// A label's row in a menu.
std::size_t row_of(const view::Menu& menu, std::string_view label) {
  const auto row = view::row_of(menu.rows, label, &view::MenuRow::label);
  REQUIRE(row.has_value());
  return row.value_or(0);
}

/// The label of the chosen row; "" for none.
std::string chosen_label(const view::Menu& menu) {
  return menu.chosen ? menu.rows.at(*menu.chosen).label : std::string{};
}

std::vector<std::string> labels(const view::Menu& menu) {
  return mov::core::to_vector(menu.rows |
                              std::views::transform(&view::MenuRow::label));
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

/// A river site's series: discharge, gage height and water temperature.
cu::SiteSeries river() {
  return site({{.id = 'a', .code = "00060"},
               {.id = 'b', .code = "00065"},
               {.id = 'c', .code = "00010"}});
}

/// A site with none of the map's parameters: water temperature alone.
cu::SiteSeries temperature_only() {
  return site({{.id = 'c', .code = "00010"}});
}

/// The site 07374000 waiting for its series.
StationChoice waiting_site() {
  return view::start_choice(ref<Usgs>("USGS-07374000"), nullptr);
}

/// The day of `now`, as Query::adopt passes it.
const std::chrono::sys_days today = std::chrono::floor<std::chrono::days>(now);

StationChoice adopted(const StationChoice& current, const cu::SiteSeries& s) {
  return mov::test::must(
      view::adopt_series(current, site_id("USGS-07374000"), s, today));
}

}  // namespace

TEST_CASE("a new session's state", "[view][query]") {
  const RequestState request;
  CHECK(request.range == view::range_of(view::RangePreset::last_3_days));
  CHECK(request.station == StationChoice{view::NoStation{}});
  CHECK(std::holds_alternative<view::NothingToFetch>(
      view::edited_request(request, now)));
}

TEST_CASE("each CO-OPS station type starts at its defaults",
          "[view][query][coops]") {
  const io::CoopsCatalog catalog = coops_catalog();
  const auto start = [&](std::string_view station) {
    return view::start_choice(ref<Coops>(station), &catalog);
  };
  const auto starts_at = [&](std::string_view station, std::string_view product,
                             std::string_view datum) {
    INFO(station);
    const StationChoice s = start(station);
    CHECK(chosen_label(view::product_menu(s)) == product);
    CHECK(chosen_label(view::datum_menu(s)) == datum);
  };
  // A gauge: observed against predicted at MSL.
  starts_at("8729840", "Water level", "MSL");
  // A prediction-only station: predictions, at MSL.
  starts_at("8769858", "Predicted only, 6 min", "MSL");
  // A Great Lakes gauge without predictions: observed, at IGLD85.
  starts_at("9063020", "Observed only, 6 min", "IGLD85");
  // An air-gap station: air gap; the datum (MSL alone) does not apply.
  starts_at("8517986", "Air gap", "MSL");
  CHECK_FALSE(view::datum_applies(start("8517986")));
  CHECK(view::datum_applies(start("8729840")));

  const view::Menu datums = view::datum_menu(start("8729840"));
  CHECK(labels(datums) == std::vector<std::string>{"MHHW", "MHW", "MTL", "MSL",
                                                   "MLW", "MLLW", "NAVD88",
                                                   "STND"});
  CHECK(datums.rows.at(6).detail == "North American Vertical Datum of 1988");
  CHECK(datums.rows.at(5).group == "Tidal");
  CHECK(datums.rows.at(6).group == "Geodetic and station");
  const view::Menu products = view::product_menu(start("8729840"));
  CHECK(products.rows.front().group == "Water level");
  CHECK(view::groups_contiguous(products.rows, &view::MenuRow::group));
}

TEST_CASE("the provider a station's choice asks", "[view][query]") {
  CHECK(view::source_of(view::start_choice(ref<Coops>("8729840"), nullptr)) ==
        core::DataSource::noaa_coops);
  CHECK(view::source_of(waiting_site()) == core::DataSource::usgs);
  CHECK(view::source_of(view::start_choice(ref<Ndbc>("42040"), nullptr)) ==
        core::DataSource::ndbc);
  CHECK_FALSE(view::source_of(view::NoStation{}).has_value());
  CHECK_FALSE(
      view::source_of(view::ProjectStation{
                          .ref = {.layer = view::LayerId{1}, .station = 0}})
          .has_value());
}

TEST_CASE("a CO-OPS station without menus says why", "[view][query][coops]") {
  const io::CoopsCatalog catalog = coops_catalog();
  const auto unlisted = [](std::string_view station,
                           view::UnlistedReason reason) {
    return view::CoopsUnlisted{
        .station = id<Coops>(station), .reason = reason, .wish = std::nullopt};
  };
  CHECK(view::start_choice(ref<Coops>("8729840"), nullptr) ==
        StationChoice{unlisted("8729840", view::UnlistedReason::no_catalog)});
  CHECK(
      view::start_choice(ref<Coops>("1234567"), &catalog) ==
      StationChoice{unlisted("1234567", view::UnlistedReason::not_in_catalog)});
  CHECK(
      view::start_choice(ref<Coops>("8729210"), &catalog) ==
      StationChoice{unlisted("8729210", view::UnlistedReason::offers_nothing)});

  view::RequestState request{
      .station = view::start_choice(ref<Coops>("1234567"), &catalog)};
  CHECK(view::product_menu(request.station) == view::Menu{});
  CHECK(view::datum_menu(request.station) == view::Menu{});
  CHECK(view::choose_product(request, 0) == EditEffect::no_such_row);
  CHECK(view::choose_datum(request, 0) == EditEffect::no_such_row);
  CHECK(view::edited_request(request, now) ==
        view::EditedRequest{
            unlisted("1234567", view::UnlistedReason::not_in_catalog)});
}

TEST_CASE("USGS, NDBC and project stations start without a CO-OPS catalog",
          "[view][query]") {
  const StationChoice usgs = waiting_site();
  CHECK(usgs ==
        StationChoice{view::UsgsChoice{.station = site_id("USGS-07374000"),
                                       .series = view::UsgsPending{}}});
  CHECK(view::series_pending(usgs));
  CHECK(view::product_menu(usgs) == view::Menu{});

  const StationChoice ndbc = view::start_choice(ref<Ndbc>("42040"), nullptr);
  CHECK(ndbc == StationChoice{view::NdbcChoice{.station = id<Ndbc>("42040"),
                                               .column = std::nullopt}});
  CHECK_FALSE(view::series_pending(ndbc));
  const view::Menu columns = view::product_menu(ndbc);
  CHECK(columns.rows.size() == view::ndbc_column_menu.size());
  CHECK(columns.rows.front().label == "Wind speed");
  CHECK(columns.rows.front().group == "Wind");
  CHECK(columns.rows.back().group == "Water");
  CHECK_FALSE(columns.chosen.has_value());  // the result's default column
  CHECK(view::datum_menu(ndbc) == view::Menu{});
  CHECK_FALSE(view::datum_applies(ndbc));

  const view::ProjectStationRef project{.layer = view::LayerId{3},
                                        .station = 7};
  const StationChoice own =
      view::start_choice(view::StationRef{project}, nullptr);
  CHECK(own == StationChoice{view::ProjectStation{.ref = project}});
  CHECK(view::product_menu(own) == view::Menu{});
  // Its series are in memory: nothing to fetch, something to show.
  CHECK(view::edited_request(view::RequestState{.station = own}, now) ==
        view::EditedRequest{view::InMemory{.station = project}});

  CHECK(view::start_choice(std::nullopt, nullptr) ==
        StationChoice{view::NoStation{}});
}

TEST_CASE("a new CO-OPS catalog relists the CO-OPS choice",
          "[view][query][coops]") {
  const io::CoopsCatalog first = coops_catalog();
  const io::CoopsCatalog second = refreshed_catalog();

  SECTION("the choice is kept where the new entry offers it") {
    view::RequestState request{
        .station = view::start_choice(ref<Coops>("8729840"), &first)};
    const view::Menu datums = view::datum_menu(request.station);
    REQUIRE(view::choose_datum(request, row_of(datums, "MHHW")) ==
            EditEffect::request_edited);
    const auto [relisted, lost] = view::relist(request.station, second);
    // Predictions are gone: the default product (observed) at MHHW, kept.
    CHECK(lost ==
          view::NoLongerOffered{cc::ProductChoice{cc::ObservedVsPredicted{}}});
    CHECK(chosen_label(view::product_menu(relisted)) == "Observed only, 6 min");
    CHECK(chosen_label(view::datum_menu(relisted)) == "MHHW");
    CHECK(coops_of(relisted).caps() == second.find(id<Coops>("8729840"))->caps);
  }
  SECTION("a station the new catalog drops is unlisted") {
    const StationChoice had = view::start_choice(ref<Coops>("8517986"), &first);
    const StationChoice gone = view::relist(had, second).choice;
    CHECK(gone == StationChoice{view::CoopsUnlisted{
                      .station = id<Coops>("8517986"),
                      .reason = view::UnlistedReason::not_in_catalog,
                      .wish = coops_of(had).wish()}});
    // Back in the next one, it is as it was left.
    CHECK(view::relist(gone, first) ==
          view::Relisted<StationChoice>{.choice = had, .gone = std::nullopt});
  }
  SECTION("an unlisted station is listed once a catalog has it") {
    const StationChoice listed =
        view::relist(view::start_choice(ref<Coops>("8729840"), nullptr), first)
            .choice;
    CHECK(listed == view::start_choice(ref<Coops>("8729840"), &first));
  }
  SECTION("every other choice is left as it is") {
    for (const StationChoice& other :
         {StationChoice{view::NoStation{}},
          view::start_choice(ref<Ndbc>("42040"), nullptr), waiting_site(),
          view::start_choice(view::StationRef{view::ProjectStationRef{
                                 .layer = view::LayerId{1}, .station = 0}},
                             nullptr)}) {
      CHECK(view::relist(other, second).choice == other);
    }
  }
}

TEST_CASE("a compare member's choice always names its station",
          "[view][query][compare]") {
  CHECK_FALSE(view::as_member(view::NoStation{}).has_value());
  const io::CoopsCatalog first = coops_catalog();
  const io::CoopsCatalog second = refreshed_catalog();
  const auto river_site = site_id("USGS-07374000");
  const std::vector<view::StationRef> every_kind{
      ref<Coops>("8729840"),
      ref<Coops>("8517986"),
      ref<Usgs>("USGS-07374000"),
      ref<Usgs>("USGS-01646500"),
      ref<Ndbc>("42040"),
      view::ProjectStationRef{.layer = view::LayerId{1}, .station = 7}};
  for (const view::StationRef& station : every_kind) {
    for (const io::CoopsCatalog* catalog :
         std::initializer_list<const io::CoopsCatalog*>{&first, &second,
                                                        nullptr}) {
      const view::MemberChoice member = view::start_member(station, catalog);
      const StationChoice choice = view::start_choice(station, catalog);
      CHECK(view::station_choice(member) == choice);
      CHECK(view::as_member(choice) == member);
      CHECK(view::station_of(member) == station);
      CHECK(view::is_fetched(member) ==
            not std::holds_alternative<view::ProjectStationRef>(station));

      const auto relisted = view::relist_member(member, second);
      const auto as_station = view::relist(choice, second);
      CHECK(view::station_of(relisted.choice) == station);
      CHECK(view::station_choice(relisted.choice) == as_station.choice);
      CHECK(relisted.gone == as_station.gone);

      const auto with_series =
          view::adopt_member(member, river_site, river(), today);
      CHECK(with_series.has_value() == (station == ref<Usgs>("USGS-07374000")));
      CHECK(with_series.transform(view::station_choice) ==
            view::adopt_series(choice, river_site, river(), today));
    }
  }
}

TEST_CASE("a USGS site's series are adopted for that site only",
          "[view][query][usgs]") {
  const StationChoice menu_of_river = adopted(waiting_site(), river());
  CHECK_FALSE(view::series_pending(menu_of_river));
  const view::Menu menu = view::product_menu(menu_of_river);
  // 00065, then 00060 (the map's parameters), then 00010; the default
  // series (gage height) chosen.
  CHECK(labels(menu) == std::vector<std::string>{
                            "name of 00065", "name of 00060", "name of 00010"});
  CHECK(menu.rows.at(0).detail == "00065");
  CHECK(menu.rows.at(0).group == "Water level and flow");
  CHECK(menu.rows.at(2).group == "Water quality");
  CHECK(menu.chosen == std::size_t{0});

  // Another site, or a station of another provider: not adopted.
  CHECK_FALSE(view::adopt_series(waiting_site(), site_id("USGS-01646500"),
                                 river(), today)
                  .has_value());
  CHECK_FALSE(
      view::adopt_series(view::start_choice(ref<Ndbc>("42040"), nullptr),
                         site_id("USGS-07374000"), river(), today)
          .has_value());
}

TEST_CASE("a second adoption keeps the user's series where it can",
          "[view][query][usgs]") {
  // The site's series fetched again (a Retry or refresh of the fetch).
  view::RequestState request{.station = adopted(waiting_site(), river())};
  REQUIRE(view::choose_product(request, 2) == EditEffect::request_edited);
  SECTION("the new menu has the user's series: kept") {
    const StationChoice again = adopted(request.station, river());
    CHECK(chosen_label(view::product_menu(again)) == "name of 00010");
  }
  SECTION("the new menu lacks it: the default series") {
    const StationChoice again =
        adopted(request.station, site({{.id = 'b', .code = "00065"}}));
    CHECK(chosen_label(view::product_menu(again)) == "name of 00065");
  }
}

TEST_CASE("the edits and their effects", "[view][query]") {
  const io::CoopsCatalog catalog = coops_catalog();
  view::RequestState request{
      .station = view::start_choice(ref<Coops>("8729840"), &catalog)};

  SECTION("range rows: the presets and Custom") {
    CHECK(view::range_menu_labels ==
          std::array<std::string_view, 5>{"Last 24 hours", "Last 3 days",
                                          "Last 5 days", "Last 30 days",
                                          "Custom range"});
  }
  SECTION("set_range") {
    const core::QueryRange custom =
        core::Between{.range = last(std::chrono::hours{2})};
    CHECK(view::set_range(request, custom) == EditEffect::request_edited);
    CHECK(view::set_range(request, custom) == EditEffect::unchanged);
    CHECK(view::range_row(request.range) == view::custom_range_row);
  }
  SECTION("a CO-OPS product and a datum it takes are request edits") {
    const view::Menu products = view::product_menu(request.station);
    CHECK(view::choose_datum(request, 0) == EditEffect::request_edited);
    CHECK(view::choose_datum(request, 99) == EditEffect::no_such_row);
    CHECK(view::choose_product(request, row_of(products, "Wind")) ==
          EditEffect::request_edited);
    CHECK(view::choose_product(request, row_of(products, "Wind")) ==
          EditEffect::unchanged);
    CHECK(view::choose_product(request, products.rows.size()) ==
          EditEffect::no_such_row);
  }
  SECTION("a datum under a met product changes the choice, not the request") {
    const view::Menu products = view::product_menu(request.station);
    REQUIRE(view::choose_product(request, row_of(products, "Wind")) ==
            EditEffect::request_edited);
    CHECK_FALSE(view::datum_applies(request.station));
    const view::EditedRequest before = view::edited_request(request, now);
    CHECK(view::choose_datum(request, 0) == EditEffect::choice_changed);
    CHECK(view::edited_request(request, now) == before);
    CHECK(chosen_label(view::datum_menu(request.station)) == "MHHW");
  }
  SECTION("an NDBC column is a display change") {
    request.station = view::start_choice(ref<Ndbc>("42040"), nullptr);
    CHECK(view::choose_product(request, 3) == EditEffect::display_changed);
    CHECK(std::get<view::NdbcChoice>(request.station).column ==
          view::NdbcColumn::wave_height);
    CHECK(view::product_menu(request.station).chosen == std::size_t{3});
    CHECK(view::choose_product(request, 3) == EditEffect::unchanged);
    CHECK(view::choose_product(request, view::ndbc_column_menu.size()) ==
          EditEffect::no_such_row);
    CHECK(view::choose_datum(request, 0) == EditEffect::no_such_row);
  }
  SECTION("a USGS series is a request edit once the series are known") {
    request.station = waiting_site();
    CHECK(view::choose_product(request, 0) == EditEffect::no_such_row);
    request.station = adopted(request.station, river());
    CHECK(view::choose_product(request, 2) == EditEffect::request_edited);
    CHECK(view::product_menu(request.station).chosen == std::size_t{2});
  }
  SECTION("no station, a project station: no menu") {
    request.station = view::NoStation{};
    CHECK(view::choose_product(request, 0) == EditEffect::no_such_row);
    CHECK_FALSE(view::series_pending(request.station));
    request.station =
        view::ProjectStation{.ref = {.layer = view::LayerId{1}, .station = 0}};
    CHECK(view::choose_product(request, 0) == EditEffect::no_such_row);
  }
}

TEST_CASE("the NDBC column Details shows", "[view][query]") {
  const auto only = [](std::initializer_list<core::Quantity> present) {
    return [present](core::Quantity q) {
      return std::ranges::contains(present, q);
    };
  };
  view::NdbcChoice choice{.station = id<Ndbc>("42040"), .column = std::nullopt};
  // Nothing chosen: the result's default column.
  CHECK(view::shown_column(choice, only({core::Quantity::wave_height,
                                         core::Quantity::air_pressure})) ==
        core::Quantity::wave_height);
  CHECK_FALSE(view::shown_column(choice, only({})).has_value());
  // The user's column, even when the result lacks it.
  choice.column = view::NdbcColumn::visibility;
  CHECK(view::shown_column(choice, only({core::Quantity::wave_height})) ==
        core::Quantity::visibility);
}

TEST_CASE("the Custom range from the date fields", "[view][query]") {
  // Days since 1970-01-01, as a zone's calendar has them; no limits.
  const auto on = [](std::int64_t ms, int day) {
    return view::RangeBound{
        .ms = ms, .day = std::chrono::sys_days{std::chrono::days{day}}};
  };
  const view::DayLimits none{.earliest = std::nullopt,
                             .today = std::chrono::sys_days::max(),
                             .horizon = view::Horizon::today};
  const auto range = view::custom_range(on(1'000, 0), on(61'000, 0), none);
  REQUIRE(range.has_value());
  CHECK(range->range.begin().time_since_epoch().count() == 1'000);
  CHECK(range->range.end().time_since_epoch().count() == 61'000);
  CHECK(view::custom_range(on(5, 0), on(5, 0), none) ==
        std::unexpected{view::CustomRangeError::empty_or_inverted});
  CHECK(view::custom_range(on(6, 0), on(5, 0), none) ==
        std::unexpected{view::CustomRangeError::empty_or_inverted});
  CHECK(view::custom_range(on(0, 0), on(core::max_abs_time_ms + 1, 0), none) ==
        std::unexpected{view::CustomRangeError::out_of_bounds});
  CHECK(view::custom_range(on(-core::max_abs_time_ms - 1, 0), on(0, 0), none) ==
        std::unexpected{view::CustomRangeError::out_of_bounds});
  CHECK(view::custom_range(on(-core::max_abs_time_ms, 0),
                           on(core::max_abs_time_ms, 0), none)
            .has_value());
}

TEST_CASE("a Custom range stays within the days a station has",
          "[view][query][history]") {
  constexpr std::int64_t day_ms = 86'400'000;
  const auto from_to = [](int first, int last) {
    const auto on = [](int day) {
      return view::RangeBound{
          .ms = day * day_ms + 1,
          .day = std::chrono::sys_days{std::chrono::days{day}}};
    };
    const std::chrono::sys_days epoch{};
    return view::custom_range(
        on(first), view::RangeBound{.ms = on(last).ms + 1, .day = on(last).day},
        view::DayLimits{.earliest = epoch,
                        .today = epoch + std::chrono::days{100},
                        .horizon = view::Horizon::today});
  };
  CHECK(from_to(0, 100).has_value());  // both limits are days it has
  CHECK(from_to(-1, 5) ==
        std::unexpected{view::CustomRangeError::before_history});
  CHECK(from_to(-9, -1) ==
        std::unexpected{view::CustomRangeError::before_history});
  CHECK(from_to(5, 101) ==
        std::unexpected{view::CustomRangeError::after_today});
  CHECK(from_to(101, 102) ==
        std::unexpected{view::CustomRangeError::after_today});
}

TEST_CASE("hourly observations are published once verified", "[view][query]") {
  const io::CoopsCatalog catalog = coops_catalog();
  view::RequestState state{
      .station = view::start_choice(ref<Coops>("8729840"), &catalog)};
  const auto with = [&](std::string_view label) {
    static_cast<void>(view::choose_product(
        state, row_of(view::product_menu(state.station), label)));
    return view::published(state.station);
  };
  CHECK(with("Water level, hourly") == view::Published::once_verified);
  CHECK(with("Observed only, hourly") == view::Published::once_verified);
  CHECK(with("Water level") == view::Published::at_once);
  CHECK(with("Observed only, 6 min") == view::Published::at_once);
  CHECK(with("Predicted only, hourly") == view::Published::at_once);
  CHECK(view::published(view::start_choice(ref<Ndbc>("42040"), nullptr)) ==
        view::Published::at_once);
}

TEST_CASE("a Custom range of predictions ends within two years",
          "[view][query][history]") {
  constexpr std::chrono::sys_days day_of_fetch{std::chrono::year{2026} / 12 /
                                               18};
  const auto until = [&](std::chrono::sys_days end) {
    const auto on = [](std::chrono::sys_days day) {
      return view::RangeBound{
          .ms = std::chrono::milliseconds{day.time_since_epoch()}.count() + 1,
          .day = day};
    };
    return view::custom_range(
        on(day_of_fetch), on(end),
        view::DayLimits{.earliest = std::nullopt,
                        .today = day_of_fetch,
                        .horizon = view::Horizon::predictions});
  };
  CHECK(until(std::chrono::year{2028} / 12 / 18).has_value());
  CHECK(until(std::chrono::year{2028} / 12 / 19) ==
        std::unexpected{view::CustomRangeError::after_predictions});
  CHECK(until(std::chrono::year{2062} / 12 / 19) ==
        std::unexpected{view::CustomRangeError::after_predictions});
}

TEST_CASE("the days a range may touch follow the chosen parameter",
          "[view][query][history]") {
  const io::CoopsCatalog catalog = coops_catalog();
  view::RequestState state{
      .station = view::start_choice(ref<Coops>("8729840"), &catalog)};
  constexpr std::chrono::sys_days two_years_on{std::chrono::year{2028} / 12 /
                                               18};
  const auto latest_with = [&](std::string_view label) {
    static_cast<void>(view::choose_product(
        state, row_of(view::product_menu(state.station), label)));
    return view::latest_day(view::day_limits(state.station, today));
  };
  CHECK(latest_with("Water level") == two_years_on);
  // A range that goes on after today is cut there without predictions.
  const auto tomorrow = today + std::chrono::days{1};
  CHECK_FALSE(view::cut_at_today(state.station, tomorrow, today));
  static_cast<void>(latest_with("Observed only, 6 min"));
  CHECK(view::cut_at_today(state.station, tomorrow, today));
  CHECK_FALSE(view::cut_at_today(state.station, today, today));
  CHECK(latest_with("Observed only, 6 min") == today);
  CHECK(latest_with("Water level, hourly") == two_years_on);
  CHECK(latest_with("Air temperature") == today);
  CHECK(latest_with("Predicted only, 6 min") == two_years_on);
  CHECK(latest_with("Observed only, hourly") == today);
  CHECK(latest_with("Predicted only, hourly") == two_years_on);
  // The other networks', no station's, and an unlisted CO-OPS station's.
  CHECK(view::day_limits(view::start_choice(ref<Ndbc>("42040"), nullptr),
                         today) ==
        view::DayLimits{
            .earliest = std::chrono::sys_days{std::chrono::year{1970} / 1 / 1},
            .today = today,
            .horizon = view::Horizon::today});
  CHECK(view::day_limits(
            view::start_choice(ref<Usgs>("USGS-07374000"), nullptr), today)
            .horizon == view::Horizon::today);
  CHECK(view::day_limits(view::NoStation{}, today).horizon ==
        view::Horizon::today);
  // No network's, as a file's: its data end where they end.
  CHECK_FALSE(view::cut_at_today(view::NoStation{}, tomorrow, today));
  CHECK(view::day_limits(view::start_choice(ref<Coops>("8729840"), nullptr),
                         today)
            .horizon == view::Horizon::today);
}

TEST_CASE("the request the state makes", "[view][query]") {
  const io::CoopsCatalog catalog = coops_catalog();
  const core::TimeRange days = last(std::chrono::hours{72});

  SECTION("CO-OPS: its product at its datum") {
    const view::RequestState request{
        .station = view::start_choice(ref<Coops>("8729840"), &catalog)};
    CHECK(
        view::edited_request(request, now) ==
        view::EditedRequest{core::ProviderRequest{cc::Request{
            .station = id<Coops>("8729840"),
            .range = days,
            .product = cc::WaterLevel{
                .kind =
                    cc::ObservedVsPredicted{.grid = cc::PairedGrid::six_minute},
                .datum = cc::Datum::msl}}}});
  }
  SECTION("NDBC: standard met, whatever the column") {
    view::RequestState request{
        .station = view::start_choice(ref<Ndbc>("42040"), nullptr)};
    REQUIRE(view::choose_product(request, 3) == EditEffect::display_changed);
    CHECK(view::edited_request(request, now) ==
          view::EditedRequest{core::ProviderRequest{core::ndbc::StdMet{
              .station = id<Ndbc>("42040"), .range = days}}});
  }
  SECTION("USGS: the series first, then the adopted series") {
    view::RequestState request{.station = waiting_site()};
    CHECK(view::edited_request(request, now) ==
          view::EditedRequest{
              view::SeriesFirst{.station = site_id("USGS-07374000")}});
    request.station = adopted(request.station, river());
    CHECK(view::edited_request(request, now) ==
          view::EditedRequest{core::ProviderRequest{
              cu::Request{cu::Continuous{.station = site_id("USGS-07374000"),
                                         .series = by("00065"),
                                         .range = days}}}});
  }
  SECTION("USGS with none of the map's parameters: not offered, never sent") {
    const view::RequestState request{
        .station = adopted(waiting_site(), temperature_only())};
    CHECK_FALSE(view::product_menu(request.station).chosen.has_value());
    CHECK(view::edited_request(request, now) ==
          view::EditedRequest{core::QueryProblem{cu::NotOffered::parameter}});
  }
  SECTION("a range that does not fit is a problem of every provider") {
    const core::Time far{std::chrono::milliseconds{core::max_abs_time_ms}};
    const core::Time later = far + std::chrono::minutes{2};
    for (const StationChoice& station :
         {view::start_choice(ref<Coops>("8729840"), &catalog),
          view::start_choice(ref<Ndbc>("42040"), nullptr),
          adopted(waiting_site(), river())}) {
      CHECK(
          view::edited_request(view::RequestState{.station = station}, later) ==
          view::EditedRequest{core::QueryProblem{core::RangeOutOfBounds{}}});
    }
  }
}

TEST_CASE(
    "the range of a session is one that could be typed, of a year at most",
    "[view][query_state]") {
  using namespace std::chrono_literals;
  using view::DayProblem;
  using view::RangeTooLong;
  const std::chrono::sys_days today{2026y / 12 / 15};
  const auto problem = [&](std::chrono::sys_days first,
                           std::chrono::sys_days last) {
    return view::imported_range_problem(
        first, last,
        {.earliest = std::chrono::sys_days{1970y / 1 / 1},
         .today = today,
         .horizon = view::Horizon::today});
  };
  CHECK_FALSE(problem(2012y / 8 / 20, 2012y / 8 / 31).has_value());
  CHECK_FALSE(problem(today, today).has_value());
  // All of a leap year, and a day more.
  CHECK_FALSE(problem(2012y / 1 / 1, 2012y / 12 / 31).has_value());
  CHECK(mov::test::must(problem(2012y / 1 / 1, 2013y / 1 / 1)) ==
        std::variant<RangeTooLong, DayProblem>{RangeTooLong{}});
  CHECK(mov::test::must(problem(1y / 1 / 1, 9999y / 12 / 31)) ==
        std::variant<RangeTooLong, DayProblem>{RangeTooLong{}});
  CHECK(mov::test::must(problem(1969y / 12 / 1, 1970y / 1 / 3)) ==
        std::variant<RangeTooLong, DayProblem>{DayProblem::before_history});
  CHECK(mov::test::must(problem(today, today + std::chrono::days{1})) ==
        std::variant<RangeTooLong, DayProblem>{DayProblem::after_today});
}
