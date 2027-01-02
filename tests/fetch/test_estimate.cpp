// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// How many requests a fetch starts with (mov/fetch/estimate.hpp).

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <utility>
#include <vector>

#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/kartverket.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/estimate.hpp"
#include "mov/fetch/plan/kartverket.hpp"
#include "mov/fetch/policy.hpp"

namespace {

namespace core = mov::core;
using mov::fetch::first_requests;
using std::chrono::days;

const core::Time now{std::chrono::sys_days{std::chrono::year{2026} / 10 / 1}};

[[nodiscard]] core::TimeRange last(days length) {
  return core::TimeRange::make(now - length, now).value();
}
[[nodiscard]] core::AppRequest level(core::coops::LevelKind kind, days length) {
  return core::coops::Request{
      .station =
          core::StationId<core::provider::Coops>::make("8761724").value(),
      .range = last(length),
      .product = core::coops::WaterLevel{.kind = kind,
                                         .datum = core::coops::Datum::mllw}};
}

}  // namespace

TEST_CASE("a fetch starts with a request for each window or file",
          "[fetch][estimate]") {
  using core::coops::Observed;
  using core::coops::ObservedLevel;
  using core::coops::ObservedVsPredicted;
  const ObservedLevel level_now{.series = Observed::six_minute};
  CHECK(first_requests(level(level_now, days{3}), now) == 1);
  CHECK(first_requests(level(level_now, days{366}), now) == 12);
  const ObservedLevel minutes{.series = Observed::one_minute};
  CHECK(first_requests(level(minutes, days{366}), now) == 92);
  CHECK(first_requests(
            level(ObservedVsPredicted{.grid =
                                          core::coops::PairedGrid::six_minute},
                  days{3}),
            now) == 2);

  const auto site =
      core::StationId<core::provider::Usgs>::make("USGS-07374000").value();
  const auto stage = core::usgs::ParameterCode::make("00065").value();
  const auto continuous = [&](days length) {
    return core::AppRequest{core::usgs::Request{core::usgs::Continuous{
        .station = site,
        .series = core::usgs::ByParameter{.parameter = stage},
        .range = last(length)}}};
  };
  CHECK(first_requests(continuous(days{366}), now) == 1);
  CHECK(first_requests(continuous(days{2001}), now) == 3);

  const core::AppRequest buoy = core::ndbc::StdMet{
      .station = core::StationId<core::provider::Ndbc>::make("42040").value(),
      .range = last(days{3})};
  CHECK(first_requests(buoy, now) >= 1);
  CHECK(first_requests(buoy, now) <= 3);
}

TEST_CASE("how long many requests take, roughly", "[fetch][estimate]") {
  using mov::fetch::host_of;
  using mov::fetch::KeyPresence;
  using mov::fetch::Origin;
  using mov::fetch::RequestsByHost;
  using mov::fetch::rough_duration;
  using namespace std::chrono_literals;
  RequestsByHost all{};
  CHECK(mov::fetch::requests_in(all) == 0);
  CHECK(rough_duration(all, KeyPresence::none) == 0ms);
  // CO-OPS: 200 ms between two.
  requests_to(all, host_of(Origin::coops_data)) = 1'200;
  CHECK(rough_duration(all, KeyPresence::none) == 4min);
  // The others are asked meanwhile, and the slowest decides.
  requests_to(all, host_of(Origin::ndbc)) = 300;
  CHECK(rough_duration(all, KeyPresence::none) == 4min);
  requests_to(all, host_of(Origin::usgs)) = 3'000;
  CHECK(rough_duration(all, KeyPresence::none) == 10min);
  CHECK(rough_duration(all, KeyPresence::present) == 5min);
  CHECK(mov::fetch::requests_in(all) == 4'500);
}

TEST_CASE("a plain gauge's samples are those of each series it asks for",
          "[fetch][estimate]") {
  using core::gauge::SeriesKey;
  using core::gauge::SeriesKeys;
  using core::provider::Kartverket;
  const auto samples = [](std::vector<SeriesKey> keys) {
    return mov::fetch::estimated_samples(core::gauge::Request<Kartverket>{
        .station = core::StationId<Kartverket>::make("OSL").value(),
        .series = SeriesKeys::make(std::move(keys)).value(),
        .range = last(days{2})});
  };
  const SeriesKey observed = SeriesKey::make("obs").value();
  CHECK(samples({observed}) == 288);
  CHECK(samples({observed, SeriesKey::make("pre").value()}) == 576);
}
