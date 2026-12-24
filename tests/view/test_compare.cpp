// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A compare member's choice and station, and which of its series a measure
// draws (mov/view/compare.hpp; docs/chart-design.md section 6.3).

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <expected>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "export_test_support.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/station.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/test/must.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

namespace core = mov::core;
namespace view = mov::view;
using core::VerticalDatum;
using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;
using mov::test::must;
using mov::test::exports::discharge;
using mov::test::exports::display_of;
using mov::test::exports::hourly;
using mov::test::exports::observed_at;
using mov::test::exports::predicted_at;
using mov::test::exports::wave_height;
using view::Measure;
using view::SitsOut;

namespace {

const view::ProjectStationRef in_a_file{.layer = view::LayerId{3},
                                        .station = 7};

/// A choice of every kind a member can have, and its station.
std::vector<std::pair<view::StationChoice, view::StationRef>> choices() {
  const auto coops = core::StationId<Coops>::make("8761724").value();
  const auto usgs = core::StationId<Usgs>::make("USGS-07374000").value();
  const auto ndbc = core::StationId<Ndbc>::make("41002").value();
  core::Capabilities<Coops> caps{};
  caps.observed = core::coops::ObservedSet{core::coops::Observed::six_minute};
  caps.datums = core::DatumTable{};
  caps.datums_offered = core::coops::DatumSet{core::coops::Datum::mllw};
  const auto offered = must(view::CoopsChoice::start(coops, caps));
  return {
      {view::ProjectStation{.ref = in_a_file}, in_a_file},
      {view::CoopsUnlisted{.station = coops,
                           .reason = view::UnlistedReason::no_catalog},
       view::CatalogRef<Coops>{.id = coops}},
      {offered, view::CatalogRef<Coops>{.id = coops}},
      {view::UsgsChoice{.station = usgs, .series = std::nullopt},
       view::CatalogRef<Usgs>{.id = usgs}},
      {view::NdbcChoice{.station = ndbc, .column = std::nullopt},
       view::CatalogRef<Ndbc>{.id = ndbc}},
  };
}

core::TimeSeries level(double value) {
  return hourly(observed_at(VerticalDatum::mllw), {value, value});
}
core::TimeSeries tide(double value) {
  return hourly(predicted_at(VerticalDatum::mllw), {value, value});
}
core::TimeSeries waves() { return hourly(wave_height, {1.0, 2.0}); }

struct Case {
  std::string_view name;
  std::vector<core::TimeSeries> series;
  std::expected<std::size_t, SitsOut> observed;
  std::expected<std::size_t, SitsOut> predicted;
  std::expected<std::size_t, SitsOut> residual;
};

std::vector<Case> cases() {
  const auto out = [](SitsOut why) { return std::unexpected{why}; };
  const SitsOut unobserved = view::NoObservations{};
  const SitsOut unpredicted = view::NoPredictions{};
  const auto undefined = [&](core::ResidualErrc why) {
    return out(view::ResidualUndefined{.why = why});
  };
  return {
      {.name = "a gauge with its tide",
       .series = {level(1.0), tide(0.5)},
       .observed = 0,
       .predicted = 1,
       .residual = 2},
      {.name = "the tide first",
       .series = {tide(0.5), waves(), level(1.0)},
       .observed = 2,
       .predicted = 0,
       .residual = 3},
      {.name = "a gauge without a tide",
       .series = {level(1.0)},
       .observed = 0,
       .predicted = out(unpredicted),
       .residual = out(unpredicted)},
      {.name = "a gauge-less prediction station",
       .series = {tide(0.5)},
       .observed = 0,
       .predicted = 0,
       .residual = out(unobserved)},
      {.name = "a buoy",
       .series = {waves()},
       .observed = 0,
       .predicted = out(unpredicted),
       .residual = out(unpredicted)},
      {.name = "a tide beside something else",
       .series = {tide(0.5), waves()},
       .observed = 1,
       .predicted = 0,
       .residual = out(unobserved)},
      {.name = "several other series: the first",
       .series = {hourly(discharge, {3.0}), waves()},
       .observed = 0,
       .predicted = out(unpredicted),
       .residual = out(unpredicted)},
      {.name = "a tide on another datum",
       .series = {level(1.0), hourly(predicted_at(VerticalDatum::msl), {0.5})},
       .observed = 0,
       .predicted = 1,
       .residual = undefined(core::ResidualErrc::datums_differ)},
      {.name = "observations that are all missing, or none",
       .series = {hourly(observed_at(VerticalDatum::mllw),
                         {std::nullopt, std::nullopt}),
                  hourly(predicted_at(VerticalDatum::mllw), {})},
       .observed = 0,
       .predicted = 1,
       .residual = 2},
      {.name = "no series at all",
       .series = {},
       .observed = out(unobserved),
       .predicted = out(unpredicted),
       .residual = out(unobserved)},
  };
}

}  // namespace

TEST_CASE("a member's choice is any but no station", "[view][compare]") {
  CHECK_FALSE(view::as_member(view::NoStation{}).has_value());
  for (const auto& [choice, station] : choices()) {
    const auto member = must(view::as_member(choice));
    CHECK(view::station_choice(member) == choice);
    CHECK(view::station_of(member) == station);
  }
}

TEST_CASE("the choice a station starts at is that station's",
          "[view][compare]") {
  for (const auto& [choice, station] : choices()) {
    const auto member =
        must(view::as_member(view::start_choice(station, nullptr)));
    CHECK(view::station_of(member) == station);
  }
}

TEST_CASE("a measure draws one series of a member, or says why none",
          "[view][compare]") {
  for (const Case& c : cases()) {
    CAPTURE(c.name);
    const auto display = display_of(c.series);
    CHECK(view::member_series(Measure::observed, *display) == c.observed);
    CHECK(view::member_series(Measure::predicted, *display) == c.predicted);
    CHECK(view::member_series(Measure::residual, *display) == c.residual);
  }
}
