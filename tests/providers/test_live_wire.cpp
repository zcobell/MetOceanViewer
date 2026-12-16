// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The live shape checks (label live; they skip unless MOV_LIVE_API=1;
// docs/providers-design.md §10.5): one small request per check, through
// the real transport, read by io's readers. Structure only: what the app
// reads is there and means what it meant when the fixtures were recorded.
// Values are never compared to a recording. An unreachable origin skips
// (live_client.hpp); a changed shape fails. The NDBC file names and header
// tokens are checked by tests/io/test_ndbc_live.cpp, the providers end to
// end by test_live_providers.cpp.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "live_client.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/read.hpp"
#include "mov/io/wire/coops.hpp"
#include "mov/io/wire/ndbc.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/io/wire/service.hpp"
#include "mov/io/wire/usgs.hpp"
#include "mov/providers/api_key.hpp"
#include "mov/providers/describe.hpp"
#include "mov/test/live.hpp"
#include "mov/test/providers/provider_test_support.hpp"

namespace {

namespace core = mov::core;
namespace cc = mov::core::coops;
namespace cu = mov::core::usgs;
namespace wire = mov::io::wire;
namespace wc = mov::io::wire::coops;
namespace wu = mov::io::wire::usgs;
using mov::test::providers::at;
using mov::test::providers::span;
using mov::test::providers::station;
using namespace std::chrono_literals;
using mov::providers::test::live::get;
using mov::providers::test::live::Reply;
using mov::providers::test::live::usgs_key;

constexpr int http_ok = 200;
constexpr int http_bad_request = 400;
constexpr int http_forbidden = 403;

// The value of a read, or the test case fails naming the io error.
template <class T>
T value_of(std::expected<T, mov::io::Error> r) {
  if (not r) {
    FAIL("read failed: " << mov::providers::describe(r.error()));
  }
  return *std::move(r);
}

// The page of a USGS reply, or the test case fails naming the refusal.
template <class Page>
mov::io::Read<Page> page_of(wu::Reply<Page> reply) {
  if (const auto* refused = std::get_if<wire::ServiceError>(&reply)) {
    FAIL("refused: " << refused->text());
  }
  return std::get<mov::io::Read<Page>>(std::move(reply));
}

// The datagetter target of one product over one window.
wire::Composed coops_target(std::string_view id, const cc::Product& product,
                            core::TimeRange window) {
  auto targets =
      wc::targets(station<core::provider::Coops>(id), product, window);
  REQUIRE(targets.has_value());
  auto* single = std::get_if<wc::SingleTarget>(&*targets);
  REQUIRE(single != nullptr);
  return std::move(single->target);
}

// The query parameter `name` of a composed target, which must have it.
std::string& parameter(wire::Composed& target, std::string_view name) {
  const auto found =
      std::ranges::find(target.query, name, &wire::QueryParam::name);
  REQUIRE(found != target.query.end());
  return found->value;
}

// Checked at compile time: a bad literal does not compile.
constexpr cu::ParameterCode discharge = *cu::ParameterCode::make("00060");

}  // namespace

TEST_CASE("CO-OPS: a refusal is the data API's error envelope",
          "[providers][live][coops]") {
  mov::test::require_live_api();
  // 1234567 is no station (recorded as error_station.json).
  const cc::Product level = cc::WaterLevel{
      .kind = cc::ObservedLevel{.series = cc::Observed::six_minute},
      .datum = cc::Datum::mllw};
  const Reply r = get(coops_target(
      "1234567", level, span(at(2026y / 10 / 1), at(2026y / 10 / 1, 13min))));
  // HTTP 200 when the fixtures were recorded (2026-10); HTTP 400 with the
  // same body since at least 2026-12-13 (providers-design section 1.1). A
  // 200 is classified, a 400 read for its refusal (decision 40): the
  // envelope decides either way.
  REQUIRE((r.status == http_ok or r.status == http_bad_request));
  if (r.status == http_bad_request) {
    CHECK(wc::read_refusal(wc::Api::data, r.text(), r.type())
              .transform(&wire::ServiceError::code) ==
          wire::ServiceErrc::station_or_system);
    return;
  }
  const auto body = wc::classify_body(wc::Api::data, r.text(), r.type());
  const auto* refused = std::get_if<wire::ServiceError>(&body);
  REQUIRE(refused != nullptr);
  CHECK(refused->code() == wire::ServiceErrc::station_or_system);
}

TEST_CASE("CO-OPS metadata: a station list and a datums table",
          "[providers][live][coops]") {
  mov::test::require_live_api();
  // The smallest list (21 bridges on 2026-10-15), with details and sensors.
  const Reply list = get(wc::station_list_target(wc::StationList::air_gap));
  REQUIRE(list.status == http_ok);
  const auto stations = value_of(wc::parse_stations(list.text(), {}));
  CHECK(not stations.value.empty());
  const Reply datums =
      get(wc::datums_target(station<core::provider::Coops>("8729840")));
  REQUIRE(datums.status == http_ok);
  const auto table = value_of(wc::parse_datums(datums.text(), {}));
  CHECK(table.value.offered.contains(cc::Datum::msl));
  CHECK(table.value.offered.contains(cc::Datum::mllw));
  CHECK(table.value.offered.contains(cc::Datum::navd88));
}

TEST_CASE("USGS: a multi-page chain of continuous values continues by cursor",
          "[providers][live][usgs]") {
  mov::test::require_live_api();
  const auto key = usgs_key();
  // Stage 1, resolution, as the provider asks it.
  const cu::Continuous request{
      .station = station<core::provider::Usgs>("USGS-01646500"),
      .series = cu::ByParameter{.parameter = discharge},
      .range = span(at(2026y / 10 / 1), at(2026y / 10 / 1, 30min))};
  const Reply resolution = get(wu::resolve_target(request), key);
  REQUIRE(resolution.status == http_ok);
  const auto series = page_of(
      value_of(wu::read_series(resolution.text(), resolution.type(), {})));
  const auto site = cu::SeriesSet::make(series.value.series);
  REQUIRE(site.has_value());
  const auto resolved = cu::resolve(request, *site);
  REQUIRE(resolved.has_value());
  REQUIRE(not resolved->epochs().empty());
  const auto& epoch = resolved->epochs().front();

  // Stage 2 with two rows a page: six 5-minute values are three pages.
  auto first = wu::data_target(epoch, request.range);
  REQUIRE(first.has_value());
  parameter(*first, "limit") = "2";
  wire::Target target = *std::move(first);
  std::vector<wu::ContinuousPage> pages;
  constexpr std::size_t at_most = 5;  // a cycle must not run on
  while (pages.size() < at_most) {
    const Reply r = get(target, key);
    REQUIRE(r.status == http_ok);
    pages.push_back(
        page_of(value_of(wu::read_continuous(r.text(), r.type(), epoch, {})))
            .value);
    const auto* next = std::get_if<wu::Next>(&pages.back().paging.next);
    if (next == nullptr) {
      break;
    }
    // Section 4.9: the chain goes on by cursor; an offset link is the
    // echo of a full last page, which the provider does not follow there.
    CHECK(next->link.url().find("cursor=") != std::string::npos);
    target = next->link;
  }
  INFO("pages: " << pages.size());
  REQUIRE(pages.size() == 3);
  CHECK(std::holds_alternative<wu::Next>(pages[0].paging.next));
  CHECK(std::holds_alternative<wu::Next>(pages[1].paging.next));
  // A full last page: an offset echo (recorded 2026-10-15) or no link.
  CHECK(not std::holds_alternative<wu::Next>(pages[2].paging.next));
  // Each page goes on where the last one ended, in time order.
  std::optional<core::Time> previous_last;
  for (const auto& page : pages) {
    CHECK(page.values.size() == 2);
    const auto extent = page.extent();
    CHECK(extent.has_value());
    if (extent) {
      if (previous_last) {
        CHECK(extent->first() > *previous_last);
      }
      previous_last = extent->last();
    }
  }
}

TEST_CASE("USGS: both shapes of a refusal", "[providers][live][usgs]") {
  mov::test::require_live_api();
  // OGC's {"code", "type", "description"}: a datetime that is no interval
  // (recorded as error_datetime.json).
  const wire::Composed bad_datetime{
      .origin = wire::Origin::usgs,
      .path = std::string{wu::items_path(wu::Endpoint::continuous)},
      .query = {{.name = "datetime", .value = "yesterday"},
                {.name = "f", .value = "json"}}};
  const Reply ogc = get(bad_datetime, usgs_key());
  REQUIRE(ogc.status == http_bad_request);
  CHECK(wu::classify_error(ogc.text(), ogc.type(), {}).code() ==
        wire::ServiceErrc::invalid_parameter);
  // api.data.gov's {"error": {"code", "message"}}: a key that is none
  // (recorded as error_invalid_key.json). The test's own string, never a
  // real key.
  const auto not_a_key = mov::providers::ApiKey::make("notakey0123456789");
  REQUIRE(not_a_key.has_value());
  const Reply refused = get(
      wu::site_series_target(station<core::provider::Usgs>("USGS-01646500")),
      *not_a_key);
  REQUIRE(refused.status == http_forbidden);
  CHECK(wu::classify_error(refused.text(), refused.type(), {}).code() ==
        wire::ServiceErrc::api_key_invalid);
}

TEST_CASE("NDBC: activestations.xml is the subset the scanner reads",
          "[providers][live][ndbc]") {
  mov::test::require_live_api();
  const Reply r = get(wire::ndbc::active_stations_target());
  REQUIRE(r.status == http_ok);
  // A format change (a DTD, nesting, another element) fails closed here.
  const auto stations =
      value_of(wire::ndbc::read_active_stations(r.text(), {}));
  // 1,354 listed on 2026-10-15; a list this short is a different file.
  constexpr std::size_t at_least = 500;
  CHECK(stations.value.size() >= at_least);
}
