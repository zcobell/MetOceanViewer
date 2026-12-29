// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A station's choice as a session keeps it (mov/view/saved_answer.hpp;
// docs/phase6-design.md section 5): there and back for each network, before and
// after its menus are known; when two questions are the same; and what a new
// catalog no longer offers of a restored choice.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <expected>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/windows.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/must.hpp"
#include "mov/test/usgs_sites.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/history_limit.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/menu_rows.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/station_ref.hpp"
#include "view_test_support.hpp"

namespace core = mov::core;
namespace cc = mov::core::coops;
namespace io = mov::io;
namespace view = mov::view;

using mov::test::must;
using mov::test::usgs::by;
using mov::test::usgs::site;
using mov::test::usgs::site_id;
using mov::test::view::catalog_from_text;
using mov::test::view::Coops;
using mov::test::view::Ndbc;
using view::DatumBy;
using view::EditEffect;

namespace {

template <class P>
core::StationId<P> id(std::string_view text) {
  auto made = core::StationId<P>::make(text);
  REQUIRE(made.has_value());
  return *std::move(made);
}

const auto pensacola = [] { return id<Coops>("8729840"); };
const auto buoy = [] { return id<Ndbc>("42040"); };
const auto river = [] { return site_id("USGS-07374000"); };

/// Pensacola, with every water level and wind, on four datums.
io::CoopsCatalog full_catalog() {
  return catalog_from_text<Coops>(mov::test::catalog_text("noaa_coops", R"(
{"id": "8729840", "name": "Pensacola", "lon": -87.2112, "lat": 30.4044,
 "coops": {"observed": ["six_minute", "hourly"], "met": ["wind"],
           "predictions": "any_interval",
           "datums_offered": ["MHHW", "MSL", "MLLW", "NAVD88"],
           "datums": {"MHHW": 0.195, "MLLW": -0.188, "NAVD88": -0.09}}})"));
}
/// The same without predictions and NAVD88.
io::CoopsCatalog poorer_catalog() {
  return catalog_from_text<Coops>(mov::test::catalog_text("noaa_coops", R"(
{"id": "8729840", "name": "Pensacola", "lon": -87.2112, "lat": 30.4044,
 "coops": {"observed": ["six_minute", "hourly"], "met": ["wind"],
           "datums_offered": ["MHHW", "MSL", "MLLW"],
           "datums": {"MHHW": 0.195, "MLLW": -0.188}}})"));
}

constexpr cc::ProductChoice hourly_observed =
    cc::ObservedLevel{.series = cc::Observed::hourly};
constexpr cc::ProductChoice hourly_pair =
    cc::ObservedVsPredicted{.grid = cc::PairedGrid::hourly};
constexpr cc::ProductChoice wind = cc::Meteorological{
    .product = cc::Met::wind, .interval = cc::MetInterval::six_minute};

view::SavedChoice coops(const cc::ProductChoice& product, cc::Datum datum,
                        DatumBy who = DatumBy::user) {
  return view::SavedCoops{
      .station = pensacola(),
      .wish =
          view::CoopsWish{.product = product, .datum = datum, .datum_by = who}};
}

const std::chrono::sys_days today{std::chrono::year{2026} / 12 / 18};

}  // namespace

TEST_CASE("a choice without menus carries its wish, there and back",
          "[view][saved]") {
  const std::vector<view::SavedChoice> every_kind{
      coops(hourly_observed, cc::Datum::navd88),
      view::SavedCoops{.station = pensacola(), .wish = std::nullopt},
      view::SavedUsgs{.station = river(), .series = by("00060", "Tailwater")},
      view::SavedUsgs{.station = river(), .series = std::nullopt},
      view::NdbcChoice{.station = buoy(),
                       .column = view::NdbcColumn::wave_height},
      view::ProjectStation{.ref = {.layer = view::LayerId{2}, .station = 5}}};
  for (const view::SavedChoice& saved : every_kind) {
    INFO(saved.index());
    const view::MemberChoice choice = view::from_saved(saved);
    CHECK(view::saved_choice(choice) == saved);
    // It names the station it was saved of.
    CHECK(view::saved_choice(
              view::start_member(view::station_of(choice), nullptr))
              .index() == saved.index());
  }
}

TEST_CASE("a catalog gives a wish its rows", "[view][saved][coops]") {
  const io::CoopsCatalog catalog = full_catalog();
  const view::SavedChoice saved =
      GENERATE_COPY(coops(hourly_observed, cc::Datum::navd88),
                    coops(wind, cc::Datum::mhhw, DatumBy::by_default),
                    coops(hourly_pair, cc::Datum::mllw, DatumBy::follows_run));
  const auto [listed, lost] = view::relist_member(
      view::from_saved(saved), catalog, cc::Datum::mhhw /* the user's pick */);
  CHECK_FALSE(lost.has_value());
  REQUIRE(std::holds_alternative<view::CoopsChoice>(listed));
  CHECK(view::saved_choice(listed) == saved);
  // Another catalog, and none any more: the choice is not lost.
  const view::MemberChoice again = view::relist_member(listed, catalog).choice;
  CHECK(again == listed);
  const io::CoopsCatalog empty =
      catalog_from_text<Coops>(mov::test::catalog_text("noaa_coops", R"(
{"id": "9063020", "name": "Buffalo", "lon": -78.89, "lat": 42.88,
 "coops": {"observed": ["six_minute"], "datums_offered": ["IGLD85"]}})"));
  const view::MemberChoice gone = view::relist_member(listed, empty).choice;
  REQUIRE(std::holds_alternative<view::CoopsUnlisted>(gone));
  CHECK(view::saved_choice(gone) == saved);
  CHECK(view::relist_member(gone, catalog).choice == listed);
}

TEST_CASE("a wish is dated and predicted as the choice it becomes",
          "[view][saved][coops]") {
  const io::CoopsCatalog catalog = full_catalog();
  for (const cc::ProductChoice& product :
       {hourly_pair, hourly_observed, wind}) {
    const view::MemberChoice waiting =
        view::from_saved(coops(product, cc::Datum::msl));
    const view::StationChoice before = view::station_choice(waiting);
    const view::StationChoice after = view::relist(before, catalog).choice;
    CHECK(view::coops_product(before) == product);
    CHECK(view::coops_product(after) == product);
    CHECK(view::published(before) == view::published(after));
    CHECK(view::day_limits(before, today).horizon ==
          view::day_limits(after, today).horizon);
  }
  CHECK(view::coops_product(view::NoStation{}) == std::nullopt);
}

TEST_CASE("a site's series give a wish its row", "[view][saved][usgs]") {
  const core::usgs::SiteSeries series = site({{.id = 'a', .code = "00060"},
                                              {.id = 'b', .code = "00065"},
                                              {.id = 'c', .code = "00010"}});
  const view::SavedChoice saved =
      view::SavedUsgs{.station = river(), .series = by("00010")};
  const auto adopted =
      must(view::adopt_member(view::from_saved(saved), river(), series, today));
  const auto& usgs = std::get<view::UsgsChoice>(adopted);
  const auto* const menu = std::get_if<view::UsgsSeriesMenu>(&usgs.series);
  REQUIRE(menu != nullptr);
  CHECK(menu->chosen_series() == by("00010"));
  CHECK(view::saved_choice(adopted) == saved);
  // A series that the site has no more falls to the default.
  const auto fallen =
      must(view::adopt_member(view::from_saved(view::SavedUsgs{
                                  .station = river(), .series = by("99999")}),
                              river(), series, today));
  CHECK(view::saved_choice(fallen) ==
        view::saved_choice(must(view::adopt_member(
            view::start_member(view::station_of(fallen), nullptr), river(),
            series, today))));
}

TEST_CASE("who chose the datum", "[view][saved][coops]") {
  const io::CoopsCatalog catalog = full_catalog();
  const auto& caps = catalog.find(pensacola())->caps;
  const auto by_whom = [&](const std::optional<cc::Datum>& picked) {
    return must(view::CoopsChoice::start(pensacola(), caps, picked)).datum_by();
  };
  CHECK(by_whom(std::nullopt) == DatumBy::by_default);
  // The user's pick at another station is theirs here too (decision 153),
  // unless this one does not serve it.
  CHECK(by_whom(cc::Datum::navd88) == DatumBy::user);
  CHECK(by_whom(cc::Datum::igld85) == DatumBy::by_default);

  auto choice = must(view::CoopsChoice::start(pensacola(), caps));
  CHECK(choice.choose_datum(choice.datum_rows().size()) ==
        EditEffect::no_such_row);
  CHECK(choice.datum_by() == DatumBy::by_default);
  // The default, picked by the user: the same request, and theirs.
  CHECK(choice.choose_datum(choice.datum_index()) ==
        EditEffect::choice_changed);
  CHECK(choice.datum_by() == DatumBy::user);
  CHECK(choice.choose_datum(choice.datum_index()) == EditEffect::unchanged);
}

TEST_CASE("the same question, whatever changes no request", "[view][saved]") {
  using core::Latest;
  using core::WindowSpan;
  const core::QueryRange week =
      Latest{.span = WindowSpan::of<7, std::chrono::days>()};
  const core::QueryRange day =
      Latest{.span = WindowSpan::of<1, std::chrono::days>()};
  const auto same = [&](const view::SavedChoice& a,
                        const view::SavedChoice& b) {
    CHECK(view::same_choice(a, b) == view::same_choice(b, a));
    CHECK(view::Question{.range = week, .choice = a} !=
          view::Question{.range = day, .choice = b});
    return view::Question{.range = week, .choice = a} ==
           view::Question{.range = week, .choice = b};
  };
  const view::SavedChoice hourly = coops(hourly_observed, cc::Datum::navd88);
  SECTION("CO-OPS") {
    CHECK(same(hourly, hourly));
    CHECK(same(hourly,
               coops(hourly_observed, cc::Datum::navd88, DatumBy::by_default)));
    CHECK_FALSE(same(hourly, coops(hourly_observed, cc::Datum::msl)));
    CHECK_FALSE(same(hourly, coops(hourly_pair, cc::Datum::navd88)));
    CHECK(same(coops(wind, cc::Datum::msl), coops(wind, cc::Datum::navd88)));
    CHECK_FALSE(same(hourly, view::SavedCoops{.station = pensacola(),
                                              .wish = std::nullopt}));
    CHECK_FALSE(same(
        hourly,
        view::SavedCoops{.station = id<Coops>("8729108"),
                         .wish = std::get<view::SavedCoops>(hourly).wish}));
  }
  SECTION("USGS") {
    const view::SavedChoice stage =
        view::SavedUsgs{.station = river(), .series = by("00065")};
    CHECK(same(stage, stage));
    CHECK_FALSE(same(
        stage, view::SavedUsgs{.station = river(), .series = by("00060")}));
    CHECK_FALSE(
        same(stage, view::SavedUsgs{.station = river(),
                                    .series = by("00065", "Tailwater")}));
  }
  SECTION("NDBC: the column shown is not asked for") {
    const view::SavedChoice waves = view::NdbcChoice{
        .station = buoy(), .column = view::NdbcColumn::wave_height};
    CHECK(same(waves,
               view::NdbcChoice{.station = buoy(), .column = std::nullopt}));
    CHECK_FALSE(same(waves, view::NdbcChoice{.station = id<Ndbc>("42001"),
                                             .column = std::nullopt}));
  }
  SECTION("two kinds of station") {
    CHECK_FALSE(same(
        hourly, view::NdbcChoice{.station = buoy(), .column = std::nullopt}));
    const view::SavedChoice own =
        view::ProjectStation{.ref = {.layer = view::LayerId{2}, .station = 5}};
    CHECK(same(own, own));
    CHECK_FALSE(same(own, hourly));
  }
  SECTION("of the query's state") {
    CHECK_FALSE(view::question_of({}).has_value());
    const auto asked = must(view::question_of(
        {.range = week,
         .station = view::station_choice(view::from_saved(hourly))}));
    CHECK(asked == view::Question{.range = week, .choice = hourly});
  }
}

TEST_CASE("what a new catalog no longer offers", "[view][saved][coops]") {
  const io::CoopsCatalog full = full_catalog();
  const io::CoopsCatalog poorer = poorer_catalog();
  const auto after = [&](const view::StationChoice& before) {
    return view::relist(before, poorer).gone;
  };
  const auto waiting = [](const view::SavedChoice& saved) {
    return view::station_choice(view::from_saved(saved));
  };
  // From a wish, and from a choice that was listed.
  const view::StationChoice pair = waiting(coops(hourly_pair, cc::Datum::msl));
  CHECK(after(pair) == view::NoLongerOffered{hourly_pair});
  CHECK(after(view::relist(pair, full).choice) ==
        view::NoLongerOffered{hourly_pair});
  CHECK(after(waiting(coops(hourly_observed, cc::Datum::navd88))) ==
        view::NoLongerOffered{cc::Datum::navd88});
  // The product names both.
  CHECK(after(waiting(coops(hourly_pair, cc::Datum::navd88))) ==
        view::NoLongerOffered{hourly_pair});
  // A datum that the product does not take is not missed.
  CHECK_FALSE(after(waiting(coops(wind, cc::Datum::navd88))).has_value());
  CHECK_FALSE(
      after(waiting(coops(hourly_observed, cc::Datum::msl))).has_value());
  CHECK_FALSE(after(view::start_choice(
                        view::StationRef{view::CatalogRef<Coops>{pensacola()}},
                        nullptr))
                  .has_value());
  CHECK_FALSE(after(view::NoStation{}).has_value());
  // No menus at all is said another way (UnlistedReason).
  const io::CoopsCatalog empty =
      catalog_from_text<Coops>(mov::test::catalog_text("noaa_coops", R"(
{"id": "9063020", "name": "Buffalo", "lon": -78.89, "lat": 42.88,
 "coops": {"observed": ["six_minute"], "datums_offered": ["IGLD85"]}})"));
  CHECK_FALSE(view::relist(pair, empty).gone.has_value());
}

// ---- The answers ----

namespace {

/// What a make() made, which must not have failed.
template <class T, class E>
T made_of(std::expected<T, E> made) {
  REQUIRE(made.has_value());
  return *std::move(made);
}

const core::Time saved_at{today + std::chrono::hours{6}};

core::TimeRange last_days(int days, core::Time end = saved_at) {
  return made_of(core::TimeRange::make(end - std::chrono::days{days}, end));
}

/// Wave heights of the buoy over `range`, whose instants were `at`.
view::SavedAnswerParts parts_of(const core::QueryRange& range,
                                const core::TimeRange& at) {
  return {
      .range = range,
      .choice = view::NdbcChoice{.station = buoy(),
                                 .column = view::NdbcColumn::wave_height},
      .at = at,
      .fetched = saved_at,
      .name = made_of(core::StationText::make("Mobile South")),
      .location = made_of(core::Location::make({.lat = 29.2, .lon = -88.2})),
      .inputs = {}};
}

const core::QueryRange three_days =
    core::Latest{.span = core::WindowSpan::of<3, std::chrono::days>()};

}  // namespace

TEST_CASE("an answer's instants are its range's", "[view][saved]") {
  const auto made = [](const core::QueryRange& range,
                       const core::TimeRange& at) {
    return view::SavedAnswer::make(parts_of(range, at));
  };
  constexpr auto other = view::SavedAnswerError::other_instants;
  // The latest 3 days were any 3 days.
  CHECK(made(three_days, last_days(3)).has_value());
  CHECK(made(three_days, last_days(3, saved_at + std::chrono::days{90}))
            .has_value());
  CHECK(made(three_days, last_days(2)) == std::unexpected{other});
  const core::QueryRange these = core::Between{.range = last_days(2)};
  CHECK(made(these, last_days(2)).has_value());
  CHECK(made(these, last_days(3)) == std::unexpected{other});
  CHECK(made(these, last_days(2, saved_at + std::chrono::hours{1})) ==
        std::unexpected{other});
}

TEST_CASE("an answer names its question, and is equal with all its parts",
          "[view][saved]") {
  const auto parts = parts_of(three_days, last_days(3));
  const auto answer = view::SavedAnswer::make(parts);
  REQUIRE(answer.has_value());
  CHECK(answer->parts() == parts);
  CHECK(answer->asked() ==
        view::Question{.range = three_days,
                       .choice = view::NdbcChoice{.station = buoy(),
                                                  .column = std::nullopt}});
  CHECK(view::SavedAnswer::make(parts) == answer);
  auto shown_otherwise = parts;
  shown_otherwise.choice =
      view::NdbcChoice{.station = buoy(), .column = std::nullopt};
  const auto other = view::SavedAnswer::make(shown_otherwise);
  REQUIRE(other.has_value());
  // The same question, and another answer.
  CHECK(other->asked() == answer->asked());
  CHECK(*other != *answer);
}

TEST_CASE("only what a network can have answered is kept", "[view][saved]") {
  const auto kept = [](const view::SavedChoice& saved) {
    return view::answered_choice(view::station_choice(view::from_saved(saved)));
  };
  const view::SavedChoice hourly = coops(hourly_observed, cc::Datum::navd88);
  CHECK(view::saved_choice(must(kept(hourly))) == hourly);
  const view::SavedChoice waves = view::NdbcChoice{
      .station = buoy(), .column = view::NdbcColumn::wave_height};
  CHECK(view::saved_choice(must(kept(waves))) == waves);
  CHECK_FALSE(
      kept(view::SavedCoops{.station = pensacola(), .wish = std::nullopt})
          .has_value());
  CHECK_FALSE(kept(view::ProjectStation{
                       .ref = {.layer = view::LayerId{2}, .station = 5}})
                  .has_value());
  CHECK_FALSE(view::answered_choice(view::NoStation{}).has_value());

  // A site with its series, which the answer keeps, and before they are here.
  const view::SavedChoice stage =
      view::SavedUsgs{.station = river(), .series = by("00065")};
  CHECK_FALSE(kept(stage).has_value());
  const core::usgs::SiteSeries series =
      site({{.id = 'a', .code = "00060"}, {.id = 'b', .code = "00065"}});
  const auto listed =
      must(view::adopt_member(view::from_saved(stage), river(), series, today));
  const auto answered =
      must(view::answered_choice(view::station_choice(listed)));
  CHECK(view::saved_choice(answered) == stage);
  CHECK(std::get<view::UsgsAnswer>(answered).site == series);
}

TEST_CASE("a saved choice chosen again", "[view][saved][coops]") {
  const io::CoopsCatalog full = full_catalog();
  const io::CoopsCatalog poorer = poorer_catalog();
  const view::SavedChoice saved = coops(hourly_observed, cc::Datum::navd88);
  const auto datum_of = [](const view::Relisted<view::MemberChoice>& made) {
    return view::chosen_datum(view::station_choice(made.choice));
  };
  SECTION("no catalog yet: as it was saved") {
    const auto made = view::choose_again(saved, nullptr, cc::Datum::mhhw);
    CHECK(view::saved_choice(made.choice) == saved);
    CHECK_FALSE(made.gone.has_value());
  }
  SECTION("with its menus") {
    const auto made = view::choose_again(saved, &full, std::nullopt);
    CHECK(view::saved_choice(made.choice) == saved);
    CHECK_FALSE(made.gone.has_value());
  }
  SECTION("the datum picked since goes first where it is served") {
    const auto made = view::choose_again(saved, &full, cc::Datum::mhhw);
    CHECK(datum_of(made) == cc::Datum::mhhw);
    CHECK(view::coops_product(view::station_choice(made.choice)) ==
          hourly_observed);
    CHECK(datum_of(view::choose_again(saved, &full, cc::Datum::igld85)) ==
          cc::Datum::navd88);
  }
  SECTION("what is gone, unless the pick stands for it") {
    CHECK(view::choose_again(saved, &poorer, std::nullopt).gone ==
          view::NoLongerOffered{cc::Datum::navd88});
    const auto picked = view::choose_again(saved, &poorer, cc::Datum::mhhw);
    CHECK(datum_of(picked) == cc::Datum::mhhw);
    CHECK_FALSE(picked.gone.has_value());
  }
}
