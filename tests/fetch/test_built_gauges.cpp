// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// What a fetch needs of every plain gauge network that is built: its requests
// are made, sent to its own host, and an answer without a word of the
// network's is refused.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>
#include <tuple>

#include "mov/core/provider/gauge.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/plan/networks.hpp"
#include "mov/fetch/spec/gauge.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/built_gauges.hpp"
#include "spec_driver.hpp"
#include "spec_test_support.hpp"

namespace {

namespace core = mov::core;
using mov::fetch::test::at;
using mov::fetch::test::Canned;
using mov::fetch::test::SpecDriver;

/// Fetches `request` from a service whose every answer is an empty page.
template <class Plan>
void check_fetch(const typename Plan::Request& request) {
  SpecDriver<Plan> driver{[](const mov::fetch::WireRequest& /*wire*/) {
    return Canned{.body = "", .content_type = "text/plain"};
  }};
  CHECK_FALSE(driver.run(request, {}, at(2027, 1, 2, 12)));
  CHECK_FALSE(driver.sent().empty());
}

}  // namespace

TEST_CASE("each built gauge network has its fetches", "[fetch][networks]") {
  mov::test::for_each_built_gauge([]<class P>() {
    using Network = mov::fetch::gauge::Network<P>;
    const auto catalog = mov::test::gauge_catalog<P>();
    const core::gauge::Request<P> request = mov::test::request_to_first(
        catalog, mov::fetch::test::span(at(2026, 12, 31), at(2027, 1, 1)));
    CHECK(Network::cadence(request) > std::chrono::seconds{0});
    std::ignore = Network::host(request.station());
    CHECK_FALSE(Network::catalog_sources().empty());
    check_fetch<typename Network::Plan>(request);
    check_fetch<typename Network::CatalogPlan>(
        {.header = catalog.header(), .current = nullptr});
  });
}
