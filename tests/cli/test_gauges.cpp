// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// The plain gauge networks on the command line: what is asked for, and a
// fetch's answer as columns.

#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "cli_harness.hpp"
#include "mov/cli/command.hpp"
#include "mov/cli/describe.hpp"
#include "mov/cli/fetch_plan.hpp"
#include "mov/cli/fetched.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/cli/selection.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/kartverket.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/must.hpp"

namespace {

namespace cli = mov::cli;
namespace core = mov::core;
namespace io = mov::io;
namespace cg = mov::core::gauge;
using Catch::Approx;
using core::LengthUnit;
using core::Quantity;
using core::VerticalDatum;
using core::provider::Kartverket;
using mov::test::must;
using Fetch = cli::GaugeFetch<Kartverket>;

cg::SeriesKey key(std::string_view text) {
  return must(cg::SeriesKey::make(std::string{text}));
}

std::vector<std::string_view> with(std::vector<std::string_view> tail) {
  std::vector<std::string_view> args{
      "fetch",      "kartverket", "--station",  "OSL", "--start",
      "2026-12-01", "--end",      "2026-12-02", "-o",  "a.csv"};
  args.insert(args.end(), tail.begin(), tail.end());
  return args;
}

Fetch fetch_of(std::vector<std::string_view> tail) {
  const auto command = cli::to_command(with(std::move(tail)));
  if (not command) {
    FAIL(command.error().subject << ": " << command.error().expected);
  }
  return std::get<Fetch>(std::get<cli::FetchCommand>(command->action).target);
}

cli::UsageErrc refused(std::vector<std::string_view> tail) {
  const auto command = cli::to_command(with(std::move(tail)));
  REQUIRE_FALSE(command);
  return command.error().code;
}

/// Its zero is `metres` below MSL.
cg::Zero zero(std::optional<core::Time> since, double metres) {
  const auto known = must(core::DatumTable::from_heights(
      VerticalDatum::stnd,
      std::array{core::DatumHeight{
          .datum = VerticalDatum::msl,
          .height = core::Length::in(metres, LengthUnit::meter)}}));
  return must(
      cg::Zero::make(VerticalDatum::stnd, {{.since = since, .table = known}}));
}

cg::OfferedSeries offered(std::string_view name, cg::Zero from) {
  return {.key = key(name),
          .label = must(core::StationText::make(std::string{name} + " level")),
          .quantity = Quantity::water_level,
          .unit = LengthUnit::meter,
          .role = cg::Role::observed,
          .predicted_by = std::nullopt,
          .zero = std::move(from),
          .days = {}};
}

core::Time at(int second) { return core::Time{std::chrono::seconds{second}}; }

/// Two values of 3 m, at 0 s and 10 s.
cg::Answered answered(std::optional<cg::Zero> from = std::nullopt) {
  return {
      .series = must(
          must(core::TimeSeries::make(
                   {at(0), at(10)},
                   {core::finite_or_missing(3.0), core::finite_or_missing(3.0)},
                   core::SeriesMeta::make({.quantity = Quantity::water_level,
                                           .label = "",
                                           .unit = LengthUnit::meter})))
              .assume_datum(VerticalDatum::stnd)),
      .zero = std::move(from),
      .mean_over = std::nullopt};
}

double value(const core::TimeSeries& series, std::size_t i) {
  return must(series.samples()[i].value());
}

}  // namespace

TEST_CASE("fetch of a plain gauge: its series and datum", "[cli][gauge]") {
  const Fetch plain = fetch_of({});
  CHECK(plain.series == std::nullopt);
  CHECK(plain.datum == std::nullopt);
  CHECK(std::get<cli::StationList<Kartverket>>(plain.selection).ids.size() ==
        1);
  const Fetch both = fetch_of({"--series", "pre,obs", "--datum", "nn2000"});
  CHECK(both.series == cg::SeriesKeys::make({key("obs"), key("pre")}));
  CHECK(both.datum == VerticalDatum::nn2000);
  CHECK(fetch_of({"--datum", "MSL"}).datum == VerticalDatum::msl);
}

TEST_CASE("fetch of a plain gauge: what it does not take", "[cli][gauge]") {
  CHECK(refused({"--product", "water_level"}) ==
        cli::UsageErrc::not_applicable);
  CHECK(refused({"--parameter", "00060"}) == cli::UsageErrc::not_applicable);
  CHECK(refused({"--datum", "sea"}) == cli::UsageErrc::bad_value);
  CHECK(refused({"--series", "obs,,pre"}) == cli::UsageErrc::bad_value);
}

TEST_CASE("the help names every network", "[cli][gauge][help]") {
  for (const std::string command : {"fetch", "stations"}) {
    const std::string help =
        mov::test::CliHarness{}.run({command, "--help"}).out;
    for (const std::string_view word : cli::network_words) {
      INFO(word);
      CHECK(help.contains(word));
    }
  }
}

TEST_CASE("a fetch takes the series it names, else the first", "[cli][gauge]") {
  const auto set = must(cg::OfferedSet::make(
      {offered("b", zero({}, 1.0)), offered("a", zero({}, 1.0))}));
  const auto keys = [&](const std::optional<cg::SeriesKeys>& wanted) {
    return core::to_vector(
        must(cli::wanted_series(set, wanted)) |
        std::views::transform([](const auto* series) { return series->key; }));
  };
  CHECK(keys(std::nullopt) == std::vector{key("b")});
  // In the station's order, not that of the keys.
  CHECK(keys(cg::SeriesKeys::make({key("a"), key("b")})) ==
        std::vector{key("b"), key("a")});
  const auto none = cli::wanted_series(set, cg::SeriesKeys{key("c")});
  REQUIRE_FALSE(none);
  CHECK(none.error() == key("c"));
}

TEST_CASE("each column is put on the datum by its own zero", "[cli][gauge]") {
  const auto set = must(cg::OfferedSet::make(
      {offered("up", zero({}, 1.0)), offered("down", zero({}, 2.0)),
       offered("quiet", zero({}, 0.0))}));
  const auto answer = [&] {
    cg::Answer out;
    out.emplace(key("up"), answered());
    out.emplace(key("down"), answered());
    return out;
  };
  const auto native = must(cli::columns_of(answer(), set, std::nullopt));
  REQUIRE(native.columns.size() == 2);
  CHECK(native.columns[0].meta().label() == "up level");
  CHECK(native.columns[0].meta().datum() == VerticalDatum::stnd);
  CHECK(value(native.columns[1], 0) == Approx(3.0));

  const auto msl = must(cli::columns_of(answer(), set, VerticalDatum::msl));
  REQUIRE(msl.columns.size() == 2);
  CHECK(msl.columns[0].meta().datum() == VerticalDatum::msl);
  CHECK(value(msl.columns[0], 0) == Approx(2.0));
  CHECK(value(msl.columns[1], 0) == Approx(1.0));
  CHECK(msl.gaps_before == std::nullopt);

  const auto nhn = cli::columns_of(answer(), set, VerticalDatum::nhn);
  REQUIRE_FALSE(nhn);
  CHECK(nhn.error().series == key("up"));
}

TEST_CASE("a datum is for heights: a fetch without one is refused",
          "[cli][gauge]") {
  cg::OfferedSeries flow = offered("flow", zero({}, 1.0));
  flow.quantity = Quantity::discharge;
  flow.unit = core::DischargeUnit::cubic_meter_per_second;
  flow.zero = std::nullopt;
  cg::OfferedSeries unleveled = offered("new", zero({}, 1.0));
  unleveled.zero = cg::Zero::unknown(VerticalDatum::stnd);
  const auto set = must(
      cg::OfferedSet::make({flow, offered("up", zero({}, 1.0)), unleveled}));
  const auto asked = [&](std::vector<cg::SeriesKey> keys) {
    return cli::gauge_offer(set, cg::SeriesKeys::make(std::move(keys)),
                            VerticalDatum::msl);
  };
  const auto refused_flow = asked({key("flow")});
  REQUIRE_FALSE(refused_flow);
  CHECK(refused_flow.error().contains("height"));
  CHECK(asked({key("flow"), key("up")}));
  // What its zero is can come with its values.
  CHECK(asked({key("new")}));
  CHECK_FALSE(
      cli::gauge_offer(set, cg::SeriesKeys{key("up")}, VerticalDatum::nhn));

  // Asked for with a height, the flow comes as it is, and that is told.
  cg::Answer answer;
  answer.emplace(key("flow"), answered());
  answer.emplace(key("up"), answered());
  const auto msl =
      must(cli::columns_of(std::move(answer), set, VerticalDatum::msl));
  REQUIRE(msl.columns.size() == 2);
  CHECK(msl.without_datum == std::vector{key("flow")});
  CHECK(cli::datum_not_applied(key("flow"), "OSL").message ==
        "station OSL: series flow is not a height: --datum does not apply to "
        "it");
}

TEST_CASE("a fetch asks for what the station offers", "[cli][gauge]") {
  const io::CatalogEntry<Kartverket> entry{
      .station = {.id = must(core::StationId<Kartverket>::make("OSL")),
                  .name = must(core::StationText::make("Oslo")),
                  .location =
                      must(core::Location::make({.lat = 59.9, .lon = 10.7})),
                  .validity = {}},
      .caps = {
          .type = core::StationType::kartverket_tide_gauge,
          .credit = std::nullopt,
          .series = must(cg::OfferedSet::make(
              {offered("b", zero({}, 1.0)), offered("a", zero({}, 1.0))}))}};
  Fetch fetch = fetch_of({});
  const auto first = must(cli::request_for(entry, fetch));
  CHECK(first.series() == cg::SeriesKeys{key("b")});
  fetch.series = cg::SeriesKeys{key("c")};
  const auto none = cli::request_for(entry, fetch);
  REQUIRE_FALSE(none);
  CHECK(none.error() == cg::NotOffered{key("c")});
}

TEST_CASE("values before the height is known are gaps, and that is told",
          "[cli][gauge]") {
  const auto set = must(cg::OfferedSet::make({offered("up", zero({}, 9.0))}));
  cg::Answer answer;
  // The zero that came with the values, and not the catalog's.
  answer.emplace(key("up"), answered(zero(at(5), 1.0)));
  const auto msl =
      must(cli::columns_of(std::move(answer), set, VerticalDatum::msl));
  REQUIRE(msl.columns.size() == 1);
  CHECK(msl.columns[0].samples()[0].is_missing());
  CHECK(value(msl.columns[0], 1) == Approx(2.0));
  CHECK(msl.gaps_before == at(5));
}
