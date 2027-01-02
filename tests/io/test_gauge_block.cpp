// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// The block of a plain gauge's station in a catalog: written and read back,
// and what a reader says of a bad one.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <expected>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "json/decode.hpp"
#include "json/gauge_block.hpp"
#include "json_blocks.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/io/detail/json.hpp"
#include "mov/io/error.hpp"
#include "mov/test/must.hpp"

namespace core = mov::core;
namespace gauge = mov::core::gauge;
namespace json = mov::io::detail::json;
using core::VerticalDatum;
using mov::io::ParseErrc;
using mov::io::detail::GaugeBlock;
using mov::test::must;

namespace {

gauge::SeriesKey key(std::string_view text) {
  return gauge::SeriesKey::make(std::string{text}).value();
}
core::StationText text(std::string_view words) {
  return core::StationText::make(std::string{words}).value();
}
core::DatumHeight above(VerticalDatum datum, double metres) {
  return {.datum = datum,
          .height = core::Length::in(metres, core::LengthUnit::meter)};
}
core::DatumTable table(VerticalDatum native,
                       std::vector<core::DatumHeight> rows) {
  return core::DatumTable::from_heights(native, rows).value();
}

/// A tide gauge whose zero was lowered by a meter in 2019, its prediction on
/// a zero of its own, and a flow that has none.
GaugeBlock full_block() {
  using std::chrono::sys_days;
  using namespace std::chrono_literals;
  auto zero =
      gauge::Zero::make(
          VerticalDatum::cd,
          {gauge::Heights{.since = std::nullopt,
                          .table = table(VerticalDatum::cd,
                                         {above(VerticalDatum::nn2000, 1.25),
                                          above(VerticalDatum::msl, 1.3)})},
           gauge::Heights{
               .since = core::Time{sys_days{2019y / 11 / 1}},
               .table = table(VerticalDatum::cd,
                              {above(VerticalDatum::nn2000, 2.25)})}})
          .value();
  return GaugeBlock{
      .type = core::StationType::kartverket_tide_gauge,
      .credit = text("A port authority"),
      .series = gauge::OfferedSet::make(
                    {gauge::OfferedSeries{
                         .key = key("obs"),
                         .label = text("Water level"),
                         .quantity = core::Quantity::water_level,
                         .unit = core::Unit{core::LengthUnit::meter},
                         .role = gauge::Role::observed,
                         .predicted_by = key("pre"),
                         .zero = zero,
                         .days = core::ValidRange::make(
                                     {.first = sys_days{1992y / 1 / 1},
                                      .last = std::nullopt})
                                     .value()},
                     gauge::OfferedSeries{
                         .key = key("pre"),
                         .label = text("Predicted tide"),
                         .quantity = core::Quantity::water_level_prediction,
                         .unit = core::Unit{core::LengthUnit::meter},
                         .role = gauge::Role::predicted,
                         .predicted_by = std::nullopt,
                         .zero = gauge::Zero::unknown(VerticalDatum::stnd),
                         .days = {}},
                     gauge::OfferedSeries{
                         .key = key("q 1/2"),
                         .label = text("Turbidity"),
                         .quantity = must(core::GenericQuantity::parse(
                             {.token = "turbidity", .standard_name = {}})),
                         .unit = must(core::parse_unit("m3 s-1")),
                         .role = gauge::Role::observed,
                         .predicted_by = std::nullopt,
                         .zero = std::nullopt,
                         .days = {}}})
                    .value()};
}

std::string written(const GaugeBlock& block) {
  std::string out;
  mov::io::detail::append_gauge_block(out, block);
  return out;
}

struct ReadBack {
  json::Decoded<std::optional<GaugeBlock>> block;
  json::Unknowns unknowns;
};

ReadBack read(std::string_view body) {
  const auto document = json::parse(body, json::gauge_block_keep, {});
  REQUIRE(document.has_value());
  json::Decoder decoder{body};
  auto block = json::gauge_block_of(decoder, document->root,
                                    core::DataSource::kartverket,
                                    "stations[].kartverket");
  return {.block = std::move(block), .unknowns = decoder.unknowns()};
}

std::string replaced(std::string in, std::string_view from,
                     std::string_view to) {
  const auto at = in.find(from);
  REQUIRE(at != std::string::npos);
  return in.replace(at, from.size(), to);
}

constexpr std::string_view one_series =
    R"({"type":"kartverket.tide_gauge","series":[{"key":"obs","label":"Level",)"
    R"("quantity":"water_level","unit":"m","role":"observed",)"
    R"("zero":{"datum":"CD","heights":[{"above":{"MSL":1.3}}]}}]})";

}  // namespace

TEST_CASE("a gauge block is written and read back", "[io][catalog][gauge]") {
  const GaugeBlock block = full_block();
  REQUIRE(mov::io::detail::check_gauge_block(block, "OSL").has_value());
  const std::string body = written(block);
  CHECK(
      body ==
      R"({"type":"kartverket.tide_gauge","credit":"A port authority","series":[)"
      R"({"key":"obs","label":"Water level","quantity":"water_level","unit":"m",)"
      R"("role":"observed","predicted_by":"pre","zero":{"datum":"CD","heights":[)"
      R"({"above":{"MSL":1.3,"NN2000":1.25}},)"
      R"({"since":"2019-11-01T00:00:00Z","above":{"NN2000":2.25}}]},)"
      R"("first":"1992-01-01"},)"
      R"({"key":"pre","label":"Predicted tide",)"
      R"("quantity":"water_level_prediction","unit":"m","role":"predicted",)"
      R"("zero":{"datum":"STND","heights":[{}]}},)"
      R"({"key":"q 1/2","label":"Turbidity","quantity":"turbidity",)"
      R"("unit":"m3 s-1","role":"observed"}]})");

  const auto back = read(body);
  const GaugeBlock& got = must(must(back.block));
  CHECK(got.type == block.type);
  CHECK(got.credit == block.credit);
  CHECK(got.series == block.series);
  CHECK_FALSE(back.unknowns.first());
  CHECK(written(got) == body);
}

TEST_CASE("a gauge block's unknown members and datums are counted",
          "[io][catalog][gauge]") {
  const auto [from, to] =
      GENERATE(std::pair{R"({"type")", R"({"extra":1,"type")"},
               std::pair{R"("key":"obs")", R"("key":"obs","extra":1)"},
               std::pair{R"("datum":"CD")", R"("datum":"CD","extra":1)"},
               std::pair{R"({"above")", R"({"extra":1,"above")"},
               std::pair{R"("MSL":1.3)", R"("MSL":1.3,"XYZ":1)"});
  const auto back = read(replaced(std::string{one_series}, from, to));
  CHECK(back.unknowns.first().has_value());
  const auto plain = read(one_series);
  CHECK(must(must(back.block)).series == must(must(plain.block)).series);
}

TEST_CASE("a series in words that are not known is left out, and counted",
          "[io][catalog][gauge]") {
  // A level, the flow beside it and the level's prediction.
  constexpr std::string_view three =
      R"({"type":"kartverket.tide_gauge","series":[{"key":"obs","label":"Level",)"
      R"("quantity":"water_level","unit":"m","role":"observed",)"
      R"("predicted_by":"pre","zero":{"datum":"CD","heights":[{}]}},)"
      R"({"key":"flow","label":"Flow","quantity":"discharge",)"
      R"("unit":"m3 s-1","role":"observed"},)"
      R"({"key":"pre","label":"Tide","quantity":"water_level_prediction",)"
      R"("unit":"ft","role":"predicted","zero":{"datum":"LAT","heights":[{}]}}]})";
  const auto keys = [](const json::Decoded<std::optional<GaugeBlock>>& block) {
    const GaugeBlock known = must(must(block));
    return mov::core::to_vector(
        known.series.view() |
        std::views::transform([](const gauge::OfferedSeries& s) {
          return std::string{s.key.view()};
        }));
  };
  REQUIRE(keys(read(three).block) ==
          std::vector<std::string>{"obs", "flow", "pre"});

  SECTION("a datum, a unit or a role") {
    const auto [from, to] =
        GENERATE(std::pair{R"("datum":"CD")", R"("datum":"XYZ")"},
                 std::pair{R"("unit":"m",)", R"("unit":"furlong",)"},
                 std::pair{R"("unit":"m","role":"observed")",
                           R"("unit":"m","role":"nowcast")"});
    CAPTURE(to);
    const auto back = read(replaced(std::string{three}, from, to));
    CHECK(keys(back.block) == std::vector<std::string>{"flow", "pre"});
    CHECK(back.unknowns.first().has_value());
  }
  SECTION("a prediction that is left out is no series' partner") {
    const auto back =
        read(replaced(std::string{three}, R"("LAT")", R"("XYZ")"));
    CHECK(keys(back.block) == std::vector<std::string>{"obs", "flow"});
    const GaugeBlock known = must(must(back.block));
    CHECK_FALSE(known.series.view().front().predicted_by);
  }
  SECTION("with its last series or its type goes the station") {
    const auto [from, to] =
        GENERATE(std::pair{R"("datum":"CD")", R"("datum":"XYZ")"},
                 std::pair{"kartverket.tide_gauge", "kartverket.lake"});
    const auto back = read(replaced(std::string{one_series}, from, to));
    REQUIRE(back.block.has_value());
    CHECK_FALSE(back.block->has_value());
    CHECK(back.unknowns.first().has_value());
  }
}

TEST_CASE("a gauge block that says what cannot be is refused",
          "[io][catalog][gauge]") {
  struct Case {
    std::string_view from;
    std::string_view to;
    ParseErrc code = ParseErrc::bad_member;
  };
  const auto c = GENERATE(
      Case{R"("type":"kartverket.tide_gauge",)", ""},
      // Another network's type.
      Case{"kartverket.tide_gauge", "geonet.tide_gauge"},
      Case{R"("key":"obs",)", ""}, Case{R"("key":"obs")", R"("key":"a,b")"},
      Case{R"("key":"obs")", R"("key":"")"},
      Case{R"("quantity":"water_level")", R"("quantity":"Water Level")"},
      Case{R"("unit":"m",)", ""}, Case{R"("unit":"m")", R"("unit":" ")"},
      // A height that says nothing of its zero.
      Case{R"(,"zero":{"datum":"CD","heights":[{"above":{"MSL":1.3}}]})", ""},
      // A partner that is not offered, and a zero of what is no height.
      Case{R"("role":"observed",)",
           R"("role":"observed","predicted_by":"pre",)"},
      Case{R"("quantity":"water_level","unit":"m")",
           R"("quantity":"wind_speed","unit":"m s-1")"},
      Case{R"([{"above":{"MSL":1.3}}])", "[]"},
      // The first heights may have no day; the others have one each, in order.
      Case{R"({"above":{"MSL":1.3}})",
           R"({"since":"2021-01-01T00:00:00Z","above":{"MSL":1.3}},)"
           R"({"since":"2020-01-01T00:00:00Z","above":{"MSL":1.4}})"},
      Case{R"({"above":{"MSL":1.3}})",
           R"({"above":{"MSL":1.3}},{"above":{"MSL":1.4}})"},
      Case{R"({"MSL":1.3})", R"({"CD":1})", ParseErrc::out_of_range},
      Case{R"("series":[{)", R"("series":[1,{)"});
  CAPTURE(c.from, c.to);
  const auto back = read(replaced(std::string{one_series}, c.from, c.to));
  REQUIRE_FALSE(back.block.has_value());
  const auto* const error =
      std::get_if<mov::io::ParseError>(&back.block.error().error);
  REQUIRE(error != nullptr);
  CHECK(error->code() == c.code);
}
