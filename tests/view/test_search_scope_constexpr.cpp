// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The search's source filter (mov/view/search_scope.hpp; decisions 105 and
// 109): the chips, their labels, and which sources each shows. shows() of a
// station is tested at run time (test_search_scope.cpp): a StationRef is a
// variant with alternatives that own memory, and libc++ 18's variant is not
// a literal type then (no constexpr destructor, P2231).

#include <catch2/catch_test_macros.hpp>
#include <cstddef>

#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/search_scope.hpp"

namespace view = mov::view;
using mov::core::provider::Coops;
using mov::core::provider::Ndbc;
using mov::core::provider::Usgs;

TEST_CASE("the chips are All, each provider, then Projects (decision 109)",
          "[view][search]") {
  STATIC_REQUIRE(view::search_scopes.size() == view::network_table.size() + 2);
  STATIC_REQUIRE(view::scope_label(view::search_scopes[0]) == "All");
  STATIC_REQUIRE(view::scope_label(view::search_scopes[1]) == "NOAA CO-OPS");
  STATIC_REQUIRE(view::scope_label(view::search_scopes[2]) == "USGS");
  STATIC_REQUIRE(view::scope_label(view::search_scopes[3]) == "NDBC");
  STATIC_REQUIRE(view::scope_label(view::search_scopes[4]) == "Projects");
  STATIC_REQUIRE(view::search_scopes[2] ==
                 view::SearchScope{
                     view::NetworkStations{.network = view::network_of<Usgs>}});
}

TEST_CASE("each chip shows its own sources", "[view][search]") {
  constexpr view::SearchScope all = view::AllStations{};
  constexpr view::SearchScope usgs =
      view::NetworkStations{.network = view::network_of<Usgs>};
  constexpr view::SearchScope projects = view::ProjectStations{};
  // All shows every source, the projects too.
  STATIC_REQUIRE(view::shows_catalog<Coops>(all));
  STATIC_REQUIRE(view::shows_catalog<Ndbc>(all));
  STATIC_REQUIRE(view::shows_projects(all));
  // A provider shows only its own.
  STATIC_REQUIRE(view::shows_catalog<Usgs>(usgs));
  STATIC_REQUIRE(not view::shows_catalog<Coops>(usgs));
  STATIC_REQUIRE(not view::shows_projects(usgs));
  // Projects shows only the project layers'.
  STATIC_REQUIRE(not view::shows_catalog<Coops>(projects));
  STATIC_REQUIRE(not view::shows_catalog<Usgs>(projects));
  STATIC_REQUIRE(not view::shows_catalog<Ndbc>(projects));
  STATIC_REQUIRE(view::shows_projects(projects));
}
