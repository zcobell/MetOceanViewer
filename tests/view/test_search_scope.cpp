// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Which stations each search chip shows (mov/view/search_scope.hpp), at run
// time: test_search_scope_constexpr.cpp says why.

#include <catch2/catch_test_macros.hpp>

#include "mov/core/provider/usgs.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/search_scope.hpp"
#include "mov/view/station_ref.hpp"

namespace view = mov::view;
using mov::core::provider::Usgs;

TEST_CASE("each chip shows its own stations", "[view][search]") {
  const auto id = mov::core::StationId<Usgs>::make("USGS-02323500");
  REQUIRE(id.has_value());
  const view::StationRef usgs_site = view::CatalogRef<Usgs>{.id = *id};
  const view::StationRef project_station =
      view::ProjectStationRef{.layer = view::LayerId{3}, .station = 0};

  const view::SearchScope all = view::AllStations{};
  CHECK(view::shows(all, usgs_site));
  CHECK(view::shows(all, project_station));

  const view::SearchScope usgs =
      view::NetworkStations{.network = view::network_of<Usgs>};
  CHECK(view::shows(usgs, usgs_site));
  CHECK_FALSE(view::shows(usgs, project_station));

  const view::SearchScope projects = view::ProjectStations{};
  CHECK_FALSE(view::shows(projects, usgs_site));
  CHECK(view::shows(projects, project_station));
}
