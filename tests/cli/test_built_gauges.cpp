// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// What the command line needs of every plain gauge network that is built.

#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <string>
#include <vector>

#include "mov/cli/fetch_plan.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/cli/selection.hpp"
#include "mov/cli/station_list.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/built_gauges.hpp"
#include "mov/test/must.hpp"

TEST_CASE("each built gauge network has its commands", "[cli][networks]") {
  namespace cli = mov::cli;
  namespace core = mov::core;
  using mov::test::must;
  mov::test::for_each_built_gauge([]<class P>() {
    const auto catalog = mov::test::gauge_catalog<P>();
    const auto& entry = catalog.entries().front();
    const std::string id{entry.station.id.value()};
    const std::vector one{entry};

    CHECK(must(cli::parse_stations_file<P>(id + "\n")).ids ==
          std::vector{entry.station.id});
    const auto selected = cli::select_stations<P>(
        catalog, cli::StationList<P>{.ids = {entry.station.id}},
        cli::offers_anything<P>(), core::every_type_of<P>(), "the catalog",
        cli::HelpTopic::fetch);
    REQUIRE(selected);
    CHECK(selected->entries == one);
    CHECK_FALSE(cli::types_text(entry).empty());
    CHECK(must(cli::format_station_list<P>(catalog.header(), one,
                                           cli::ListFormat::csv))
              .contains(id));
    CHECK(must(cli::format_station_show<P>(catalog.header(), entry,
                                           cli::ListFormat::text))
              .contains(id));
  });
}
