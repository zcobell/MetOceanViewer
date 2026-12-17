// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// view::StationRef (docs/gui-design.md section 4.2): a station by identity,
// never by index; regular and ordered.

#include <catch2/catch_test_macros.hpp>
#include <compare>
#include <concepts>
#include <cstdint>
#include <set>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

#include "mov/core/station.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

template <class P>
view::StationRef catalog_ref(std::string_view id) {
  const auto made = core::StationId<P>::make(id);
  REQUIRE(made.has_value());
  return view::CatalogRef<P>{.id = *made};
}

view::StationRef project_ref(std::uint32_t layer, std::uint32_t station) {
  return view::ProjectStationRef{.layer = view::LayerId{layer},
                                 .station = station};
}

}  // namespace

TEST_CASE("a StationRef has no default and is a regular, ordered value",
          "[view][station_ref]") {
  STATIC_REQUIRE(not std::is_default_constructible_v<view::StationRef>);
  STATIC_REQUIRE(std::totally_ordered<view::StationRef>);
  STATIC_REQUIRE(std::copyable<view::StationRef>);
  STATIC_REQUIRE(std::totally_ordered<view::ProjectStationRef>);
  // A provider's id cannot name another provider's station.
  STATIC_REQUIRE(not std::is_constructible_v<view::CatalogRef<Coops>,
                                             core::StationId<Usgs>>);
}

TEST_CASE("StationRefs compare by provider, then by id",
          "[view][station_ref]") {
  const auto pensacola = catalog_ref<Coops>("8729840");
  CHECK(pensacola == catalog_ref<Coops>(" 8729840 "));
  CHECK(pensacola != catalog_ref<Coops>("8729841"));
  CHECK(catalog_ref<Coops>("8729840") < catalog_ref<Coops>("8729841"));
  // One id text in two providers names two stations.
  CHECK(catalog_ref<Ndbc>("41001") !=
        view::StationRef{view::CatalogRef<Ndbc>{
            .id = *core::StationId<Ndbc>::make("41002")}});
  // Ordered by alternative first: CO-OPS, USGS, NDBC, project.
  CHECK(catalog_ref<Coops>("9999999") < catalog_ref<Usgs>("USGS-00000001"));
  CHECK(catalog_ref<Usgs>("USGS-99999999") < catalog_ref<Ndbc>("00000"));
  CHECK(catalog_ref<Ndbc>("ZZZZZ") < project_ref(0, 0));
}

TEST_CASE("project StationRefs compare by layer, then station",
          "[view][station_ref]") {
  CHECK(project_ref(2, 5) == project_ref(2, 5));
  CHECK(project_ref(2, 5) != project_ref(3, 5));
  CHECK(project_ref(2, 5) < project_ref(2, 6));
  CHECK(project_ref(2, 9) < project_ref(3, 0));
}

TEST_CASE("StationRefs key a set", "[view][station_ref]") {
  const std::set<view::StationRef> refs{
      catalog_ref<Usgs>("usgs-07374000"), catalog_ref<Coops>("8729840"),
      project_ref(1, 0), catalog_ref<Usgs>("USGS-07374000")};
  CHECK(refs.size() == 3);
  CHECK(refs.contains(catalog_ref<Usgs>("USGS-07374000")));
  CHECK(std::holds_alternative<view::CatalogRef<Coops>>(*refs.begin()));
}
