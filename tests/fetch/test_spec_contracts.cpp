// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What every provider spec promises the machine and the job
// (docs/providers-design.md §5.7, §6.11): a Received unit always holds a
// parsed slot; a target goes to the origin its spec names (the Network
// attaches the USGS key by the wire target's origin); a unit's requests are
// spelled when it is planned, so a file that cannot be named is
// UnsupportedRange, never a unit without exchanges.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/windows.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/catalog.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/fetch/spec/github.hpp"
#include "mov/fetch/spec/ndbc.hpp"
#include "mov/fetch/spec/usgs.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/io/wire/service.hpp"
#include "spec_test_support.hpp"

namespace {

namespace core = mov::core;
namespace cc = mov::core::coops;
namespace cu = mov::core::usgs;
namespace f = mov::fetch;
using f::test::at;
using f::test::span;

/// Every target of every initial unit goes where the spec says.
template <class S>
void check_origins(const typename S::Request& request) {
  const auto units = S::initial(request, at(2026, 10, 16));
  REQUIRE(units);
  REQUIRE(not units->empty());
  for (const auto& unit : *units) {
    const auto targets = S::targets(request, unit);
    REQUIRE(not targets.empty());
    for (const auto& target : targets) {
      CHECK(S::origin(target) ==
            mov::io::wire::origin_of(S::wire(target).target));
    }
  }
}

}  // namespace

TEST_CASE("a unit is Received only when a slot has data",
          "[fetch][spec][contract]") {
  using R = f::Received<int>;
  CHECK(not R::make({f::Absent{}, f::Absent{}}).has_value());
  CHECK(not R::make({}).has_value());
  const auto r = R::make({f::Absent{}, 7, 9});
  REQUIRE(r.has_value());
  if (r) {
    CHECK(r->first() == 7);
    CHECK(r->slot_results().size() == 3);
    CHECK(std::holds_alternative<f::Absent>(r->slot_results()[0]));
    CHECK(R{*r}.into_first() == 7);
    CHECK(R{*r}.into_slot_results().size() == 3);
  }
}

TEST_CASE("every spec's targets go to the origin its wire request names",
          "[fetch][spec][contract]") {
  const auto range = span(at(2026, 10, 1), at(2026, 10, 2));
  check_origins<f::coops::DataSpec>(cc::Request{
      .station = f::test::station<core::provider::Coops>("8729840"),
      .range = range,
      .product = cc::WaterLevel{
          .kind = cc::ObservedVsPredicted{.grid = cc::PairedGrid::six_minute},
          .datum = cc::Datum::msl}});
  const auto usgs_station =
      f::test::station<core::provider::Usgs>("USGS-01646500");
  check_origins<f::usgs::SeriesSpec<cu::Continuous>>(cu::Continuous{
      .station = usgs_station,
      .series = cu::ByParameter{.parameter = *cu::ParameterCode::make("00060")},
      .range = range});
  check_origins<f::usgs::SeriesSpec<core::StationId<core::provider::Usgs>>>(
      usgs_station);
  check_origins<f::ndbc::StdMetSpec>(core::ndbc::StdMet{
      .station = f::test::station<core::provider::Ndbc>("41002"),
      .range = span(at(2025, 6, 1), at(2026, 10, 2))});
  check_origins<f::catalog::CoopsListsSpec>({});
  check_origins<f::catalog::UsgsCatalogSpec>({});
  check_origins<f::catalog::NdbcCatalogSpec>({});
  check_origins<f::github::ReleaseSpec>({});
}

TEST_CASE("an NDBC file that cannot be named is UnsupportedRange",
          "[fetch][spec][contract]") {
  const core::ndbc::StdMet request{
      .station = f::test::station<core::provider::Ndbc>("41002"),
      .range = span(at(2026, 1, 1), at(2026, 2, 1))};
  const auto spelled = f::ndbc::spell(
      request, {f::ndbc::Historical{.year = std::chrono::year{10'000}}});
  REQUIRE(not spelled);
  CHECK(std::holds_alternative<f::UnsupportedRange>(spelled.error()));
  const auto fine = f::ndbc::spell(
      request, {f::ndbc::Historical{.year = std::chrono::year{2025}}});
  REQUIRE(fine);
  CHECK(fine->size() == 1);
}

TEST_CASE("the series picker's rows are a set: a repeated id fails",
          "[fetch][spec][contract]") {
  const cu::SeriesInfo row{
      .id = *cu::TimeSeriesId::make("66a4e3fb8abe42fcb0942b5c0fe98f68"),
      .parameter = *cu::ParameterCode::make("00060"),
      .statistic = cu::StatisticId::instantaneous(),
      .parameter_name = "Discharge",
      .primary = true,
      .unit = std::nullopt,
      .validity = {}};
  const auto set = f::usgs::series_set_of({row});
  REQUIRE(set);
  CHECK(set->value.size() == 1);
  const auto twice = f::usgs::series_set_of({row, row});
  REQUIRE(not twice);
  CHECK(std::holds_alternative<f::DuplicateSeries>(twice.error()));
}

TEST_CASE("a merge asked to stop is Cancelled", "[fetch][spec][contract]") {
  const core::StopToken stopped{[] { return true; }};
  const auto merged = f::ndbc::StdMetSpec::merge(
      core::ndbc::StdMet{
          .station = f::test::station<core::provider::Ndbc>("41002"),
          .range = span(at(2026, 1, 1), at(2026, 2, 1))},
      {}, stopped);
  REQUIRE(not merged);
  CHECK(std::holds_alternative<core::Cancelled>(merged.error()));
}

TEST_CASE("an entity tag is 1 to 1024 visible ASCII bytes",
          "[fetch][spec][contract]") {
  const auto tag = f::EntityTag::make(R"(W/"abc")");
  REQUIRE(tag.has_value());
  CHECK(tag.transform([](const f::EntityTag& t) { return t.view(); }) ==
        std::optional<std::string_view>{R"(W/"abc")"});
  CHECK(not f::EntityTag::make("").has_value());
  CHECK(not f::EntityTag::make("a b").has_value());
  CHECK(not f::EntityTag::make("tag\r\nX-Injected: 1").has_value());
  CHECK(not f::EntityTag::make("\xC3\xA9").has_value());
  CHECK(f::EntityTag::make(std::string(f::EntityTag::max_bytes, 'a'))
            .has_value());
  CHECK(not f::EntityTag::make(std::string(f::EntityTag::max_bytes + 1, 'a'))
                .has_value());
}

TEST_CASE("a service that says 'too many requests' in its answer",
          "[fetch][spec]") {
  using mov::io::wire::Origin;
  using mov::io::wire::ServiceErrc;
  using mov::io::wire::ServiceError;
  // The same error as a 429's, so the same pause.
  CHECK(
      mov::fetch::refused(ServiceError::rate_limited(
          Origin::qld_water, "too many requests", std::chrono::seconds{30})) ==
      mov::fetch::Error{
          mov::fetch::RateLimited{.origin = Origin::qld_water,
                                  .retry_after = std::chrono::seconds{30}}});
  const ServiceError other = ServiceError::make(
      Origin::qld_water, ServiceErrc::invalid_parameter, "no such station");
  CHECK(mov::fetch::refused(other) == mov::fetch::Error{other});
}
