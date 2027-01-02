// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// What the catalogs need of every plain gauge network that is built.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>

#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/built_gauges.hpp"
#include "mov/test/must.hpp"

TEST_CASE("each built gauge network has its catalogs", "[io][networks]") {
  namespace io = mov::io;
  using mov::test::must;
  mov::test::for_each_built_gauge([]<class P>() {
    const io::Catalog<P> current = mov::test::gauge_catalog<P>();
    REQUIRE_FALSE(current.empty());
    CHECK(current.find(current.entries().front().station.id) ==
          &current.entries().front());

    const std::string text = must(io::format_station_catalog(current));
    const auto again =
        io::parse_station_catalog(text, current.header().generated, {});
    REQUIRE(again);
    CHECK(must(io::catalog_of<P>(*again)).value == current);

    CHECK(io::choose_catalog(current, current).origin ==
          io::CatalogOrigin::snapshot);
    auto header = current.header();
    header.generated += std::chrono::days{1};
    const io::Catalog<P> newer = must(io::Catalog<P>::make(
        header, {current.entries().begin(), current.entries().end()}));
    CHECK(io::accept_refresh(current, newer));
    CHECK_FALSE(io::accept_refresh(newer, current));
  });
}
