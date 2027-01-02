// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// The plain gauges' vocabulary: keys, zeros, what a station offers, requests,
// and a series put on another datum.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/datum_shift.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/kartverket.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/core/windows.hpp"
#include "mov/test/must.hpp"
#include "series_ops_helpers.hpp"
#include "test_helpers.hpp"

namespace core = mov::core;
namespace gauge = mov::core::gauge;
using core::LengthUnit;
using core::Missing;
using core::Quantity;
using core::StationIdError;
using core::VerticalDatum;
using core::provider::Kartverket;
using gauge::Heights;
using gauge::OfferedSeries;
using gauge::OfferedSet;
using gauge::Role;
using gauge::SeriesKey;
using gauge::SeriesKeys;
using gauge::Zero;
using mov::test::at_ms;
using mov::test::axis_of;
using mov::test::level_meta;
using mov::test::must;
using mov::test::val;

namespace {

SeriesKey key(std::string_view text) {
  return SeriesKey::make(std::string{text}).value();
}

core::StationText text(std::string_view words) {
  return core::StationText::make(std::string{words}).value();
}

/// `datum` is `metres` above `native`.
core::DatumTable table(VerticalDatum native, VerticalDatum datum,
                       double metres) {
  return core::DatumTable::from_heights(
             native,
             std::array{core::DatumHeight{
                 .datum = datum,
                 .height = core::Length::in(metres, LengthUnit::meter)}})
      .value();
}

core::DatumTable only(VerticalDatum native) {
  return core::DatumTable::from_heights(native, {}).value();
}

/// A gauge whose zero was 1 m below NHN, and from t = 100 on 2 m below.
Zero moved_zero() {
  return Zero::make(VerticalDatum::stnd,
                    {Heights{.since = std::nullopt,
                             .table = table(VerticalDatum::stnd,
                                            VerticalDatum::nhn, 1.0)},
                     Heights{.since = at_ms(100),
                             .table = table(VerticalDatum::stnd,
                                            VerticalDatum::nhn, 2.0)}})
      .value();
}

OfferedSeries level(std::string_view name) {
  return {.key = key(name),
          .label = text("Water level"),
          .quantity = Quantity::water_level,
          .unit = LengthUnit::meter,
          .role = Role::observed,
          .predicted_by = std::nullopt,
          .zero = Zero::unknown(VerticalDatum::stnd),
          .days = {}};
}

OfferedSeries prediction(std::string_view name) {
  OfferedSeries out = level(name);
  out.quantity = Quantity::water_level_prediction;
  out.role = Role::predicted;
  return out;
}

core::TimeSeries series(core::TimeAxis times, std::vector<core::Sample> samples,
                        VerticalDatum datum = VerticalDatum::stnd,
                        core::Unit unit = LengthUnit::meter) {
  return core::TimeSeries::make(std::move(times), std::move(samples),
                                level_meta(unit, datum))
      .value();
}

}  // namespace

TEST_CASE("a series key is a name without comma or control character",
          "[core][gauge]") {
  const SeriesKey stage = key("level-stage-i-15_min-mASD");
  CHECK(stage.view() == "level-stage-i-15_min-mASD");
  CHECK(SeriesKey::make("Wasserstand über NHN").has_value());
  CHECK(SeriesKey::make("") == std::unexpected{StationIdError::empty});
  for (const std::string bad : {"a,b", "a\nb", "a\x7F", "\xFF"}) {
    CHECK(SeriesKey::make(bad) == std::unexpected{StationIdError::invalid});
  }
  CHECK(SeriesKey::make(std::string(128, 'k')).has_value());
  CHECK_FALSE(SeriesKey::make(std::string(129, 'k')).has_value());
}

TEST_CASE("a set of keys has one order and no repeats", "[core][gauge]") {
  CHECK_FALSE(SeriesKeys::make({}).has_value());
  const auto keys =
      must(SeriesKeys::make({key("pre"), key("obs"), key("pre")}));
  CHECK(keys == SeriesKeys::make({key("obs"), key("pre")}));
  CHECK(keys.view().size() == 2);
  CHECK(keys.contains(key("obs")));
  CHECK_FALSE(keys.contains(key("other")));
  CHECK(SeriesKeys{key("obs")} == SeriesKeys::make({key("obs")}));
}

TEST_CASE("a zero has heights in time order, each with the native datum",
          "[core][gauge]") {
  CHECK(Zero::make(VerticalDatum::stnd, {}) ==
        std::unexpected{Zero::Error::empty});
  CHECK(Zero::make(VerticalDatum::stnd,
                   {Heights{.since = std::nullopt,
                            .table = only(VerticalDatum::cd)}}) ==
        std::unexpected{Zero::Error::lacks_native});
  const Heights undated{.since = std::nullopt,
                        .table = only(VerticalDatum::stnd)};
  const auto dated = [](std::int64_t ms) {
    return Heights{.since = at_ms(ms), .table = only(VerticalDatum::stnd)};
  };
  const auto order = std::unexpected{Zero::Error::not_in_time_order};
  CHECK(Zero::make(VerticalDatum::stnd, {dated(1), undated}) == order);
  CHECK(Zero::make(VerticalDatum::stnd, {undated, undated}) == order);
  CHECK(Zero::make(VerticalDatum::stnd, {dated(2), dated(2)}) == order);
  CHECK(Zero::make(VerticalDatum::stnd, {dated(2), dated(1)}) == order);
  CHECK(Zero::make(VerticalDatum::stnd, {undated, dated(-5), dated(1)})
            .has_value());

  CHECK(moved_zero().reaches(VerticalDatum::nhn));
  CHECK(moved_zero().reaches(VerticalDatum::stnd));
  CHECK_FALSE(moved_zero().reaches(VerticalDatum::msl));
  CHECK_FALSE(Zero::unknown(VerticalDatum::stnd).reaches(VerticalDatum::nhn));
}

TEST_CASE("an offered set has unique keys and sound predictions",
          "[core][gauge]") {
  using Error = OfferedSet::Error;
  CHECK(OfferedSet::make({}) == std::unexpected{Error::empty});
  CHECK(OfferedSet::make({level("a"), level("b"), level("a")}) ==
        std::unexpected{Error::repeated_key});

  OfferedSeries observed = level("obs");
  observed.predicted_by = key("pre");
  const auto set = OfferedSet::make({observed, prediction("pre")});
  REQUIRE(set.has_value());
  REQUIRE(set->find(key("pre")) != nullptr);
  CHECK(set->find(key("pre"))->role == Role::predicted);
  CHECK(set->find(key("none")) == nullptr);
  CHECK(gauge::keys_of(set->view().front()) ==
        SeriesKeys::make({key("obs"), key("pre")}));
  CHECK(gauge::keys_of(set->view().back()) == SeriesKeys{key("pre")});

  const auto bad = std::unexpected{Error::bad_prediction};
  CHECK(OfferedSet::make({observed}) == bad);
  CHECK(OfferedSet::make({observed, level("pre")}) == bad);
  OfferedSeries of_itself = prediction("pre");
  of_itself.predicted_by = key("pre");
  CHECK(OfferedSet::make({of_itself}) == bad);
  OfferedSeries flow = prediction("pre");
  flow.quantity = Quantity::discharge;
  flow.unit = core::DischargeUnit::cubic_meter_per_second;
  flow.zero = std::nullopt;
  CHECK(OfferedSet::make({observed, flow}) == bad);

  flow.zero = Zero::unknown(VerticalDatum::stnd);
  CHECK(OfferedSet::make({flow}) == std::unexpected{Error::zero_of_no_height});
  OfferedSeries in_flow_unit = level("x");
  in_flow_unit.unit = core::DischargeUnit::cubic_meter_per_second;
  CHECK(OfferedSet::make({in_flow_unit}) ==
        std::unexpected{Error::zero_of_no_height});
  // Nobody knowing how high it lies is Zero::unknown, and not no zero.
  OfferedSeries without_zero = level("x");
  without_zero.zero = std::nullopt;
  CHECK(OfferedSet::make({without_zero}) ==
        std::unexpected{Error::height_without_zero});
}

TEST_CASE("the heights that two answers know of one zero are joined",
          "[core][gauge]") {
  const auto zero = [](std::optional<core::Time> since, VerticalDatum datum,
                       double metres) {
    return Zero::make(
               VerticalDatum::stnd,
               {Heights{.since = since,
                        .table = table(VerticalDatum::stnd, datum, metres)}})
        .value();
  };
  const Zero first = zero(std::nullopt, VerticalDatum::nhn, 1.0);
  const Zero later = zero(at_ms(100), VerticalDatum::nhn, 2.0);
  CHECK(Zero::joined(first, later) == moved_zero());
  CHECK(Zero::joined(later, first) == moved_zero());
  CHECK(Zero::joined(moved_zero(), moved_zero()) == moved_zero());
  CHECK(Zero::joined(first, moved_zero()) == moved_zero());

  // Of one time each may know another datum.
  const Zero both =
      must(Zero::joined(first, zero(std::nullopt, VerticalDatum::msl, 1.25)));
  CHECK(both.heights().size() == 1);
  CHECK(both.reaches(VerticalDatum::nhn));
  CHECK(both.reaches(VerticalDatum::msl));
  CHECK(Zero::joined(first, Zero::unknown(VerticalDatum::stnd)) == first);

  // Two heights of one time.
  CHECK(Zero::joined(moved_zero(), zero(at_ms(100), VerticalDatum::nhn, 2.1)) ==
        std::nullopt);
  // A hundredth of a millimeter is the rounding of a table's sums.
  CHECK(Zero::joined(first, zero(std::nullopt, VerticalDatum::nhn, 1.00001)) ==
        first);
  CHECK(Zero::joined(first, Zero::unknown(VerticalDatum::cd)) == std::nullopt);
}

TEST_CASE("a surface is of a zero and the datum that is shown",
          "[core][gauge]") {
  const Zero near = moved_zero();
  const Zero far = Zero::make(VerticalDatum::stnd,
                              {Heights{.since = std::nullopt,
                                       .table = table(VerticalDatum::stnd,
                                                      VerticalDatum::cd, 9.0)}})
                       .value();
  const auto of = [](std::string_view name, const Zero& zero,
                     VerticalDatum shown) {
    return gauge::surface_of(key(name), zero, shown);
  };
  // Each above its own zero, which has one name.
  CHECK(of("up", near, VerticalDatum::stnd) !=
        of("down", far, VerticalDatum::stnd));
  CHECK(of("obs", near, VerticalDatum::stnd) ==
        of("pre", near, VerticalDatum::stnd));
  // Chart datum is one surface of the station, whatever was shifted to it.
  CHECK(of("up", Zero::unknown(VerticalDatum::cd), VerticalDatum::cd) ==
        of("down", far, VerticalDatum::cd));
  // Nothing tells two unknown zeros to be one.
  const Zero unknown = Zero::unknown(VerticalDatum::stnd);
  CHECK(of("up", unknown, VerticalDatum::stnd) !=
        of("down", unknown, VerticalDatum::stnd));
  CHECK(of("up", unknown, VerticalDatum::stnd) ==
        of("up", unknown, VerticalDatum::stnd));
}

TEST_CASE("each value is shifted by the height of its time", "[core][gauge]") {
  // The zero is 1 m below NHN, later 2 m below: on NHN values are lower.
  const auto on_nhn = gauge::on_datum(
      series(axis_of({0, 99, 100, 101, 102}),
             {val(5.0), val(5.0), val(5.0), Missing{}, core::Dry{}}),
      moved_zero(), VerticalDatum::nhn);
  REQUIRE(on_nhn.has_value());
  CHECK(on_nhn->series ==
        series(axis_of({0, 99, 100, 101, 102}),
               {val(4.0), val(4.0), val(3.0), Missing{}, core::Dry{}},
               VerticalDatum::nhn));
  CHECK_FALSE(on_nhn->gaps_before.has_value());

  SECTION("in the series' unit") {
    const auto feet =
        gauge::on_datum(series(axis_of({0}), {val(10.0)}, VerticalDatum::stnd,
                               LengthUnit::foot),
                        moved_zero(), VerticalDatum::nhn);
    REQUIRE(feet.has_value());
    const double metre =
        core::Length::in(1.0, LengthUnit::meter).as(LengthUnit::foot);
    CHECK(feet->series.samples().front() == val(10.0 - metre));
  }
  SECTION("and on the native datum nothing changes") {
    const auto same = series(axis_of({0, 100}), {val(5.0), val(6.0)});
    CHECK(gauge::on_datum(same, moved_zero(), VerticalDatum::stnd) ==
          gauge::OnDatum{.series = same, .gaps_before = std::nullopt});
  }
}

TEST_CASE("values of a time without a height are gaps, and are told",
          "[core][gauge]") {
  const auto known = [](std::optional<core::Time> since) {
    return Heights{
        .since = since,
        .table = table(VerticalDatum::stnd, VerticalDatum::nhn, 1.0)};
  };
  const auto values =
      series(axis_of({0, 50, 100}), {val(5.0), val(5.0), val(5.0)});
  const auto expected =
      series(axis_of({0, 50, 100}), {Missing{}, val(4.0), val(4.0)},
             VerticalDatum::nhn);

  SECTION("before the first height") {
    const auto zero = Zero::make(VerticalDatum::stnd, {known(at_ms(50))});
    CHECK(gauge::on_datum(values, zero.value(), VerticalDatum::nhn) ==
          gauge::OnDatum{.series = expected, .gaps_before = at_ms(50)});
  }
  SECTION("in a first stretch of unknown height") {
    const auto zero = Zero::make(
        VerticalDatum::stnd,
        {Heights{.since = std::nullopt, .table = only(VerticalDatum::stnd)},
         known(at_ms(50))});
    CHECK(gauge::on_datum(values, zero.value(), VerticalDatum::nhn) ==
          gauge::OnDatum{.series = expected, .gaps_before = at_ms(50)});
  }
  SECTION("in a later stretch, which no beginning tells") {
    const auto zero = Zero::make(
        VerticalDatum::stnd,
        {known(std::nullopt),
         Heights{.since = at_ms(50), .table = only(VerticalDatum::stnd)},
         known(at_ms(100))});
    CHECK(gauge::on_datum(values, zero.value(), VerticalDatum::nhn) ==
          gauge::OnDatum{.series = series(axis_of({0, 50, 100}),
                                          {val(4.0), Missing{}, val(4.0)},
                                          VerticalDatum::nhn),
                         .gaps_before = std::nullopt});
  }
  SECTION("but nothing is told when nothing was lost") {
    const auto zero = Zero::make(VerticalDatum::stnd, {known(at_ms(-10))});
    CHECK_FALSE(gauge::on_datum(values, zero.value(), VerticalDatum::nhn)
                    .value()
                    .gaps_before.has_value());
  }
}

TEST_CASE("a datum that is out of reach is an error, never zero",
          "[core][gauge]") {
  const auto values = series(axis_of({0}), {val(5.0)});
  const auto missing = [](VerticalDatum d) {
    return std::unexpected{core::ShiftError{core::MissingOffset{d}}};
  };
  CHECK(gauge::on_datum(values, moved_zero(), VerticalDatum::msl) ==
        missing(VerticalDatum::msl));
  // The series is on another surface than the zero says.
  CHECK(gauge::on_datum(series(axis_of({0}), {val(5.0)}, VerticalDatum::cd),
                        moved_zero(),
                        VerticalDatum::nhn) == missing(VerticalDatum::cd));
  const auto no_datum =
      core::TimeSeries::make(axis_of({0}), {val(5.0)},
                             level_meta(LengthUnit::meter, std::nullopt))
          .value();
  CHECK(gauge::on_datum(no_datum, moved_zero(), VerticalDatum::nhn) ==
        std::unexpected{core::ShiftError{core::UnknownSourceDatum{}}});
}

TEST_CASE("the zero that came with the data wins over the catalog's",
          "[core][gauge]") {
  OfferedSeries offered = level("obs");
  gauge::Answered answered{.series = series(axis_of({0}), {val(5.0)}),
                           .zero = std::nullopt,
                           .mean_over = std::nullopt};
  CHECK(gauge::zero_of(answered, nullptr) == nullptr);
  REQUIRE(gauge::zero_of(answered, &offered) != nullptr);
  CHECK(*gauge::zero_of(answered, &offered) == offered.zero);
  answered.zero = moved_zero();
  CHECK(*gauge::zero_of(answered, &offered) == moved_zero());
  CHECK(*gauge::zero_of(answered, nullptr) == moved_zero());
}

TEST_CASE("a query of a plain gauge asks for series that the station offers",
          "[core][gauge][query]") {
  const auto id = core::StationId<Kartverket>::make("bgo").value();
  OfferedSeries observed = level("obs");
  observed.predicted_by = key("pre");
  const core::Capabilities<Kartverket> caps{
      .type = core::StationType::kartverket_tide_gauge,
      .credit = std::nullopt,
      .series = OfferedSet::make({observed, prediction("pre")}).value()};
  CHECK(core::station_types(caps) ==
        core::TypeSet{core::StationType::kartverket_tide_gauge});

  // One request for the observed series and its prediction.
  const gauge::Query query{
      .series = gauge::keys_of(observed),
      .range = core::Between{
          .range = core::TimeRange::make(at_ms(0), at_ms(1000)).value()}};
  const auto request = core::make_request(id, caps, query, at_ms(5000));
  REQUIRE(request.has_value());
  CHECK(request->station() == id);
  CHECK(request->series() == SeriesKeys::make({key("obs"), key("pre")}));
  CHECK(request->range() ==
        core::TimeRange::make(at_ms(0), at_ms(1000)).value());
  // Nothing but make_request makes one.
  STATIC_CHECK_FALSE(std::is_aggregate_v<gauge::Request<Kartverket>>);
  STATIC_CHECK_FALSE(std::is_constructible_v<gauge::Request<Kartverket>,
                                             core::StationId<Kartverket>,
                                             SeriesKeys, core::TimeRange>);

  const gauge::Query other{.series = SeriesKeys{key("flow")},
                           .range = query.range};
  const auto refused = core::make_request(id, caps, other, at_ms(5000));
  REQUIRE_FALSE(refused.has_value());
  CHECK(core::to_query_problem(refused.error()) ==
        core::QueryProblem{gauge::NotOffered{.series = key("flow")}});

  const gauge::Query too_early{
      .series = query.series,
      .range = core::Latest{
          .span = must(core::WindowSpan::make(std::chrono::hours{1}))}};
  const auto out = core::make_request(
      id, caps, too_early,
      core::Time{std::chrono::milliseconds{-core::max_abs_time_ms}});
  REQUIRE_FALSE(out.has_value());
  CHECK(core::to_query_problem(out.error()) ==
        core::QueryProblem{core::RangeOutOfBounds{}});
}
