// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The providers end to end against the live APIs (label live; they skip
// unless MOV_LIVE_API=1; docs/providers-design.md §10.5): one small fetch
// per provider through a Network over the real QnamTransport, as the app
// and the CLI run them, with the Network's own retries. Structure only: the
// fetch succeeds and has the shape the request asks for (or, for a refused
// request, fails with the refusal). An unreachable
// origin skips; any other failure fails, with its description.

#include <QFuture>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>

#include "live_client.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/error.hpp"
#include "mov/io/wire/github.hpp"
#include "mov/io/wire/service.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/describe.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/qnam_transport.hpp"
#include "mov/providers/update_check.hpp"
#include "mov/test/live.hpp"
#include "mov/test/providers/provider_test_support.hpp"

namespace {

namespace core = mov::core;
namespace cc = mov::core::coops;
namespace cu = mov::core::usgs;
using mov::providers::Network;
using mov::providers::QnamTransport;
using mov::providers::test::live::skip_if_unreachable;
using mov::test::providers::at;
using mov::test::providers::finish;
using mov::test::providers::span;
using mov::test::providers::station;
using namespace std::chrono_literals;

// A Network over the real transport, with the USGS key of the environment.
std::unique_ptr<Network> live_network() {
  auto network = std::make_unique<Network>(mov::providers::NetworkOptions{},
                                           std::make_unique<QnamTransport>());
  network->set_usgs_key(mov::providers::test::live::usgs_key());
  return network;
}

// Each fetch's own deadline: the Network retries with backoff (up to four
// attempts, a Retry-After of up to 120 s) and would otherwise outlast any
// bound; past it the fetch fails DeadlineExceeded, which skips. The drive's
// bound is a backstop: a fetch that outlives its own deadline is a bug.
constexpr std::chrono::milliseconds fetch_deadline = 150s;
constexpr std::chrono::milliseconds drive_bound = 180s;
constexpr mov::providers::FetchOptions live_options{.timeout = fetch_deadline};

// The fetch's value; skips when the origin was unreachable, else fails
// naming the failure.
template <class V>
const V& value_of(
    const std::expected<mov::providers::Result<V>, mov::test::DriveError>& r) {
  if (not r) {
    FAIL("the fetch outlived its own deadline (a bug, not an outage)");
  }
  if (not *r) {
    skip_if_unreachable(r->error());
    FAIL("fetch failed: " << mov::providers::describe(r->error()));
  }
  return (*r)->value;
}
// A view into a temporary would dangle.
template <class V>
const V& value_of(
    std::expected<mov::providers::Result<V>, mov::test::DriveError>&&) = delete;

// Checked at compile time: a bad literal does not compile.
constexpr cu::ParameterCode discharge = *cu::ParameterCode::make("00060");

}  // namespace

TEST_CASE("CO-OPS: an hour of six-minute water level",
          "[providers][live][coops]") {
  mov::test::require_live_api();
  const auto network = live_network();
  mov::providers::CoopsProvider provider{*network};
  const auto r = finish(
      provider.fetch(
          cc::Request{
              .station = station<core::provider::Coops>("8729840"),
              .range = span(at(2026y / 10 / 1), at(2026y / 10 / 1, 1h)),
              .product =
                  cc::WaterLevel{
                      .kind =
                          cc::ObservedLevel{.series = cc::Observed::six_minute},
                      .datum = cc::Datum::msl}},
          live_options),
      drive_bound);
  const auto& value = value_of(r);
  REQUIRE(std::holds_alternative<core::TimeSeries>(value.data));
  CHECK(std::get<core::TimeSeries>(value.data).size() == 10);
}

TEST_CASE("CO-OPS: a refusal reaches the caller as the refusal it states",
          "[providers][live][coops][decision-40]") {
  mov::test::require_live_api();
  // 8729840 has no IGLD (the cassette coops_refusal_400): HTTP 400 since
  // 2026-12, read for its refusal through the real transport (decision 40).
  const auto network = live_network();
  mov::providers::CoopsProvider provider{*network};
  const auto r = finish(
      provider.fetch(
          cc::Request{
              .station = station<core::provider::Coops>("8729840"),
              .range = span(at(2026y / 10 / 1), at(2026y / 10 / 1, 1h)),
              .product =
                  cc::WaterLevel{
                      .kind =
                          cc::ObservedLevel{.series = cc::Observed::six_minute},
                      .datum = cc::Datum::igld85}},
          live_options),
      drive_bound);
  REQUIRE(r);
  REQUIRE(not *r);
  skip_if_unreachable(r->error());
  const auto* refused =
      std::get_if<mov::io::wire::ServiceError>(&r->error().error);
  INFO(mov::providers::describe(r->error()));
  REQUIRE(refused != nullptr);
  CHECK(refused->code() == mov::io::wire::ServiceErrc::datum_unavailable);
}

TEST_CASE("USGS: two hours of discharge, resolved then fetched",
          "[providers][live][usgs]") {
  mov::test::require_live_api();
  const auto network = live_network();
  mov::providers::UsgsProvider provider{*network};
  const auto r =
      finish(provider.fetch(
                 cu::Continuous{
                     .station = station<core::provider::Usgs>("USGS-01646500"),
                     .series = cu::ByParameter{.parameter = discharge},
                     .range = span(at(2026y / 10 / 1), at(2026y / 10 / 1, 2h))},
                 live_options),
             drive_bound);
  const auto& value = value_of(r);
  REQUIRE(std::holds_alternative<core::TimeSeries>(value.data));
  const auto& series = std::get<core::TimeSeries>(value.data);
  CHECK(series.size() == 24);  // 5-minute values
  CHECK(series.meta().quantity() ==
        core::QuantityId{core::Quantity::discharge});
}

TEST_CASE("NDBC: the last day of a buoy, from today's files",
          "[providers][live][ndbc]") {
  mov::test::require_live_api();
  const auto network = live_network();
  mov::providers::NdbcProvider provider{*network};
  // The plan depends on the clock (realtime2, this month's latest file). A
  // buoy that stopped reporting has NoData: the next is asked (41002 was
  // silent on 2026-12-13); none with data fails.
  const auto now =
      std::chrono::floor<std::chrono::hours>(std::chrono::system_clock::now());
  const core::Time end{std::chrono::duration_cast<std::chrono::milliseconds>(
      now.time_since_epoch())};
  for (const std::string_view id : {"44013", "46042", "41002"}) {
    const auto r = finish(
        provider.fetch(
            core::ndbc::StdMet{.station = station<core::provider::Ndbc>(id),
                               .range = span(end - std::chrono::days{1}, end)},
            live_options),
        drive_bound);
    if (r and not *r and
        std::holds_alternative<mov::fetch::NoData>(r->error().error)) {
      WARN(id << " has no data for the last day: a silent buoy");
      continue;
    }
    const auto& value = value_of(r);
    CHECK(not value.data.columns().empty());
    return;
  }
  FAIL("no buoy had data for the last day");
}

TEST_CASE("GitHub: the latest release, as the update check reads it",
          "[providers][live][update]") {
  mov::test::require_live_api();
  const auto network = live_network();
  mov::providers::UpdateCheck check{*network};
  const auto r = finish(check.fetch(), drive_bound);  // one attempt
  const auto& release = value_of(r);
  CHECK(not release.info.tag.empty());
  CHECK(
      release.info.url.starts_with(mov::io::wire::github::release_page_prefix));
}
