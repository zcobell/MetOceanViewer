// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// Kartverket's fetches over recorded answers: observed and predicted values,
// and the catalog with each gauge's levels.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/kartverket.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/plan/kartverket.hpp"
#include "mov/fetch/spec/gauge.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/io/error.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/wire/kartverket.hpp"
#include "mov/io/wire/service.hpp"
#include "mov/test/gauge_request.hpp"
#include "mov/test/must.hpp"
#include "spec_driver.hpp"
#include "spec_test_support.hpp"

namespace {

namespace core = mov::core;
namespace cg = mov::core::gauge;
namespace wk = mov::io::wire::kartverket;
using Catch::Approx;
using core::VerticalDatum;
using core::provider::Kartverket;
using mov::fetch::WireRequest;
using mov::fetch::test::at;
using mov::fetch::test::Canned;
using mov::fetch::test::fixture_text;
using mov::fetch::test::query_value;
using mov::fetch::test::span;
using mov::fetch::test::SpecDriver;
using mov::fetch::test::url_of;
using mov::test::must;
using Network = mov::fetch::gauge::Network<Kartverket>;
using Data = SpecDriver<Network::Plan>;
using Build = SpecDriver<Network::CatalogPlan>;

cg::Request<Kartverket> request(std::vector<cg::SeriesKey> series,
                                core::TimeRange range) {
  return mov::test::gauge_request<Kartverket>("OSL", std::move(series), range);
}

Canned recorded(std::string_view name) {
  return Canned{.body = fixture_text("io/kartverket/" + std::string{name}),
                .content_type = "text/xml; charset=utf-8"};
}

/// Every request answered with one recorded body.
Data::Answer always(std::string name) {
  return [name = std::move(name)](const WireRequest& /*wire*/) {
    return recorded(name);
  };
}

/// Ny-Ålesund's levels as if they were those of `gauge`.
Canned levels_of(std::string_view gauge) {
  constexpr std::string_view theirs = "code=\"NYA\"";
  Canned out = recorded("levels_NYA.xml");
  out.body.replace(out.body.find(theirs), theirs.size(),
                   "code=\"" + std::string{gauge} + '"');
  return out;
}

/// The list and Oslo's levels; the other gauges' levels are `others`, or
/// Ny-Ålesund's.
Build::Answer service(std::optional<Canned> others = std::nullopt) {
  return [others = std::move(others)](const WireRequest& wire) {
    const std::string url = url_of(wire.target);
    if (query_value(url, "tide_request") == "stationlist") {
      return recorded("stations.xml");
    }
    const std::string gauge = query_value(url, "stationcode");
    return gauge == "OSL" ? recorded("levels_OSL.xml")
                          : others.value_or(levels_of(gauge));
  };
}

/// A list of `count` gauges.
Canned list_of(std::size_t count) {
  Canned out = recorded("no_data.xml");
  out.body = "<tide><stationinfo>";
  constexpr std::string_view letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
  for (const std::size_t i : std::views::iota(std::size_t{0}, count)) {
    const std::string code{letters[i / 676], letters[i / 26 % 26],
                           letters[i % 26]};
    std::format_to(std::back_inserter(out.body),
                   "<location name=\"Gauge {0}\" code=\"{0}\" "
                   "latitude=\"60.0\" longitude=\"5.0\" type=\"PERM\"/>",
                   code);
  }
  out.body += "</stationinfo></tide>";
  return out;
}

const core::Time today = at(2027, 1, 2, 12);

double height(const cg::OfferedSet& offered, VerticalDatum datum) {
  const cg::Zero& zero = must(offered.view().front().zero);
  return must(zero.heights().front().table.offset(datum, VerticalDatum::cd))
      .as(core::LengthUnit::meter);
}

const mov::io::CatalogEntry<Kartverket>& gauge(
    const mov::io::Catalog<Kartverket>& catalog, std::string_view id) {
  const auto* const entry =
      catalog.find(mov::fetch::test::station<Kartverket>(id));
  REQUIRE(entry != nullptr);
  return *entry;
}

}  // namespace

TEST_CASE("kartverket: both series come with one request",
          "[fetch][spec][kartverket]") {
  Data driver{always("both.xml")};
  const auto got =
      driver.run(request({wk::observed_key(), wk::predicted_key()},
                         span(at(2027, 1, 2, 1), at(2027, 1, 2, 9, 1))),
                 {}, today);
  REQUIRE(got);
  REQUIRE(driver.sent().size() == 1);
  CHECK(query_value(driver.sent().front(), "datatype") == "all");
  CHECK(got->value.at(wk::observed_key()).series.size() == 49);
  CHECK(got->value.at(wk::predicted_key()).series.size() == 49);
}

TEST_CASE("kartverket: from the recorded answers to a height on each datum",
          "[fetch][spec][kartverket]") {
  Data data{always("observed.xml")};
  const auto got = data.run(
      request({wk::observed_key()}, span(at(2026, 12, 1), at(2026, 12, 2))), {},
      today);
  REQUIRE(got);
  const core::TimeSeries& observed = got->value.at(wk::observed_key()).series;
  REQUIRE(observed.times().front() == at(2026, 12, 1));

  Build build{service()};
  const auto catalog = build.run(
      {.header = {.generated = today, .sources = {}}, .current = nullptr}, {},
      today);
  REQUIRE(catalog);
  const cg::Zero zero =
      must(gauge(catalog->value, "OSL").caps.series.view().front().zero);
  const auto first_on = [&](VerticalDatum datum) {
    const auto shown = must(cg::on_datum(observed, zero, datum));
    CHECK(shown.gaps_before == std::nullopt);
    return must(shown.series.samples()[0].value());
  };
  // Oslo's levels above its chart datum: NN2000 at 74.7 cm, MSL at 71.9 cm.
  CHECK(first_on(VerticalDatum::cd) == Approx(0.992));
  CHECK(first_on(VerticalDatum::nn2000) == Approx(0.245));
  CHECK(first_on(VerticalDatum::msl) == Approx(0.273));
}

TEST_CASE("kartverket: a series that it does not have is not guessed",
          "[fetch][spec][kartverket]") {
  Data driver{always("both.xml")};
  const auto key = must(cg::SeriesKey::make("surge"));
  const auto got =
      driver.run(request({wk::observed_key(), key},
                         span(at(2027, 1, 2, 1), at(2027, 1, 2, 9))),
                 {}, today);
  REQUIRE_FALSE(got);
  const auto* const unknown =
      std::get_if<mov::fetch::UnknownSeries>(&got.error().error);
  REQUIRE(unknown != nullptr);
  CHECK(unknown->key == key);
  CHECK(driver.sent().empty());
}

TEST_CASE("kartverket: a few minutes past a year are a whole step",
          "[fetch][spec][kartverket]") {
  Data driver{always("no_data.xml")};
  CHECK_FALSE(driver.run(request({wk::predicted_key()},
                                 span(at(2026, 1, 1), at(2027, 1, 1, 0, 3))),
                         {}, today));
  REQUIRE(driver.sent().size() == 2);
  CHECK(query_value(driver.sent()[1], "fromtime") == "2027-01-01T00:00");
  CHECK(query_value(driver.sent()[1], "totime") == "2027-01-01T00:09");
}

TEST_CASE("kartverket: the values of another gauge are an error",
          "[fetch][spec][kartverket]") {
  Data driver{[](const WireRequest& /*wire*/) {
    Canned other = recorded("observed.xml");
    other.body.replace(other.body.find("OSL"), 3, "BGO");
    return other;
  }};
  const auto got = driver.run(
      request({wk::observed_key()}, span(at(2026, 12, 1), at(2026, 12, 2))), {},
      today);
  REQUIRE_FALSE(got);
  CHECK_FALSE(std::holds_alternative<mov::fetch::NoData>(got.error().error));
}

TEST_CASE("kartverket: a list longer than the network is no catalog",
          "[fetch][spec][catalog][kartverket]") {
  const auto built_of = [](std::size_t count) {
    Build driver{[count](const WireRequest& wire) {
      const std::string url = url_of(wire.target);
      return query_value(url, "tide_request") == "stationlist"
                 ? list_of(count)
                 : levels_of(query_value(url, "stationcode"));
    }};
    auto got = driver.run(
        {.header = {.generated = today, .sources = {}}, .current = nullptr}, {},
        today);
    return std::pair{std::move(got), driver.sent().size()};
  };
  const auto [longest, sent] = built_of(1'000);
  REQUIRE(longest);
  CHECK(longest->value.size() == 1'000);
  CHECK(sent == 1'001);
  const auto [refused, sent_for_it] = built_of(1'001);
  REQUIRE_FALSE(refused);
  CHECK(std::get<mov::io::FormatError>(refused.error().error).code ==
        mov::io::FormatErrc::too_many_stations);
  CHECK(sent_for_it == 1);
}

TEST_CASE("kartverket: a long range is asked for year by year",
          "[fetch][spec][kartverket]") {
  Data driver{always("no_data.xml")};
  const auto got = driver.run(
      request({wk::predicted_key()}, span(at(2025, 1, 1), at(2027, 12, 1))), {},
      today);
  REQUIRE_FALSE(got);
  CHECK(std::holds_alternative<mov::fetch::NoData>(got.error().error));
  REQUIRE(driver.sent().size() == 3);
  CHECK(query_value(driver.sent()[0], "totime") == "2025-12-31T23:59");
  CHECK(query_value(driver.sent()[1], "fromtime") == "2026-01-01T00:00");
  CHECK(query_value(driver.sent()[2], "totime") == "2027-11-30T23:59");
}

TEST_CASE("kartverket: nothing measured is asked of a time to come",
          "[fetch][spec][kartverket]") {
  const core::TimeRange next_year = span(at(2028, 1, 1), at(2028, 2, 1));
  Data driver{always("no_data.xml")};
  CHECK_FALSE(driver.run(request({wk::observed_key()}, next_year), {}, today));
  CHECK(driver.sent().empty());
  CHECK_FALSE(driver.run(request({wk::predicted_key()}, next_year), {}, today));
  CHECK(driver.sent().size() == 1);
}

TEST_CASE("kartverket: a refusal is an error, though HTTP says 200",
          "[fetch][spec][kartverket]") {
  Data driver{always("unknown_station.xml")};
  const auto got = driver.run(
      request({wk::observed_key()}, span(at(2026, 12, 1), at(2026, 12, 2))), {},
      today);
  REQUIRE_FALSE(got);
  CHECK_FALSE(std::holds_alternative<mov::fetch::NoData>(got.error().error));
  CHECK(driver.sent().size() == 1);  // and is not asked again
}

TEST_CASE("kartverket: the catalog has each gauge's levels",
          "[fetch][spec][catalog][kartverket]") {
  Build driver{service()};
  const auto got = driver.run(
      {.header = {.generated = today, .sources = {}}, .current = nullptr}, {},
      today);
  REQUIRE(got);
  CHECK(got->trail.warnings.empty());
  CHECK(driver.sent().size() == 5);
  REQUIRE(got->value.entries().size() == 4);
  const auto& oslo = gauge(got->value, "OSL");
  CHECK(oslo.station.name.view() == "Oslo");
  const cg::OfferedSet& offered = oslo.caps.series;
  REQUIRE(offered.view().size() == 2);
  CHECK(offered.view()[0].predicted_by == wk::predicted_key());
  CHECK(offered.view()[0].zero == offered.view()[1].zero);
  CHECK(height(offered, VerticalDatum::nn2000) == Approx(0.747));
  CHECK(height(gauge(got->value, "NYA").caps.series, VerticalDatum::msl) ==
        Approx(0.952));
}

TEST_CASE("kartverket: a gauge whose levels are lost keeps the ones it had",
          "[fetch][spec][catalog][kartverket]") {
  const auto build =
      [](std::optional<Canned> others,
         std::shared_ptr<const mov::io::Catalog<Kartverket>> current) {
        Build driver{service(std::move(others))};
        return driver.run({.header = {.generated = today, .sources = {}},
                           .current = std::move(current)},
                          mov::fetch::test::lenient(), today);
      };
  const Canned broken{.status = 404, .body = "", .content_type = "text/html"};
  const auto first = build(std::nullopt, nullptr);
  REQUIRE(first);
  const auto again =
      build(broken,
            std::make_shared<const mov::io::Catalog<Kartverket>>(first->value));
  REQUIRE(again);
  CHECK(again->value.entries().size() == first->value.entries().size());
  CHECK(height(gauge(again->value, "NYA").caps.series, VerticalDatum::msl) ==
        Approx(0.952));
  // With none to keep, its heights are above a zero of unknown height.
  const auto new_one = build(broken, nullptr);
  REQUIRE(new_one);
  CHECK(gauge(new_one->value, "NYA").caps.series.view().front().zero ==
        cg::Zero::unknown(VerticalDatum::cd));
}
