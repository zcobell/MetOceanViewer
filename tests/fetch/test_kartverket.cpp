// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// Kartverket's fetches over recorded answers: observed and predicted values,
// and the catalog with each gauge's levels.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/kartverket.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/plan/kartverket.hpp"
#include "mov/fetch/spec/gauge.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/wire/kartverket.hpp"
#include "mov/io/wire/service.hpp"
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
  return {.station = mov::fetch::test::station<Kartverket>("OSL"),
          .series = must(cg::SeriesKeys::make(std::move(series))),
          .range = range};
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

/// The list and Oslo's levels; the other gauges' levels are `others`.
Build::Answer service(Canned others) {
  return [others = std::move(others)](const WireRequest& wire) {
    const std::string url = url_of(wire.target);
    if (query_value(url, "tide_request") == "stationlist") {
      return recorded("stations.xml");
    }
    return query_value(url, "stationcode") == "OSL" ? recorded("levels_OSL.xml")
                                                    : others;
  };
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
  Build driver{service(recorded("levels_NYA.xml"))};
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
      [](Canned others,
         std::shared_ptr<const mov::io::Catalog<Kartverket>> current) {
        Build driver{service(std::move(others))};
        return driver.run({.header = {.generated = today, .sources = {}},
                           .current = std::move(current)},
                          mov::fetch::test::lenient(), today);
      };
  const Canned broken{.status = 404, .body = "", .content_type = "text/html"};
  const auto first = build(recorded("levels_NYA.xml"), nullptr);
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
