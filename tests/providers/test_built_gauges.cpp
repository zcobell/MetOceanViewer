// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// What the providers need of every plain gauge network that is built: each of
// them fetches, builds its catalog, loads one and refreshes it.

#include <catch2/catch_test_macros.hpp>
#include <memory>

#include "mov/fetch/plan/networks.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/gauge_provider.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/transport.hpp"
#include "mov/test/built_gauges.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/scratch_dir.hpp"

TEST_CASE("each built gauge network has its provider and its catalogs",
          "[providers][networks]") {
  using namespace mov::providers;
  using namespace mov::test::providers;
  using namespace std::chrono_literals;
  mov::test::for_each_built_gauge([]<class P>() {
    const mov::test::ScratchDir dir;
    auto fake = fake_network(
        [](const HttpRequest&) {
          return FakeResponse{.what = FakeAnswer{.status = 404}};
        },
        NetworkOptions{.clock_start = at(2027y / 1 / 2, 12h)});
    const auto catalog = mov::test::gauge_catalog<P>();

    GaugeProvider<P> provider{*fake.network};
    const auto got = finish(provider.fetch(mov::test::request_to_first(
        catalog, span(at(2026y / 12 / 31), at(2027y / 1 / 1)))));
    REQUIRE(got);
    CHECK_FALSE(*got);
    CHECK_FALSE(fake.log->requests.empty());

    const auto built = finish(CatalogBuilder{*fake.network}.fetch<P>());
    REQUIRE(built);
    CHECK_FALSE(*built);

    CatalogStore store{*fake.network, dir.path()};
    CHECK(finish(store.load<P>()));
    const auto refreshed = finish(
        store.refresh<P>(std::make_shared<const mov::io::Catalog<P>>(catalog))
            .settled);
    REQUIRE(refreshed);
    CHECK_FALSE(refreshed->outcome);
  });
}
