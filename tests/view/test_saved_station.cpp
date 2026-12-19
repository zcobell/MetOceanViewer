// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Favorites' and recents' entries (mov/view/saved_station.hpp;
// docs/gui-design.md §4.8): `<provider token>:<id>` both ways.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mov/core/station.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/saved_station.hpp"
#include "mov/view/station_ref.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;

template <core::Provider P>
view::StationRef ref(const char* id) {
  auto made = core::StationId<P>::make(id);
  REQUIRE(made.has_value());
  return view::CatalogRef<P>{.id = *made};
}

}  // namespace

TEST_CASE("a saved station reads each catalog provider's token",
          "[view][saved_station]") {
  for (const auto& [text, expected] :
       {std::pair{"noaa_coops:8761724", ref<core::provider::Coops>("8761724")},
        std::pair{"usgs:USGS-01646500",
                  ref<core::provider::Usgs>("USGS-01646500")},
        std::pair{"ndbc:42001", ref<core::provider::Ndbc>("42001")}}) {
    INFO(text);
    const auto station = view::parse_saved_station(text);
    REQUIRE(station.has_value());
    CHECK(view::to_station_ref(*station) == expected);
    CHECK(view::format_saved_station(*station) == text);
    CHECK(view::saved_station_of(expected) == station);
  }
}

TEST_CASE("a saved station's id is brought to its canonical form",
          "[view][saved_station]") {
  const auto usgs = view::parse_saved_station("usgs:usgs-01646500");
  REQUIRE(usgs.has_value());
  CHECK(view::format_saved_station(*usgs) == "usgs:USGS-01646500");
  const auto ndbc = view::parse_saved_station("ndbc: burl1 ");
  REQUIRE(ndbc.has_value());
  CHECK(view::format_saved_station(*ndbc) == "ndbc:BURL1");
}

TEST_CASE("text that names no catalog station is no saved station",
          "[view][saved_station]") {
  for (const char* text :
       {"", "8761724", ":8761724", "noaa_coops:", "noaa_coops:876172",
        "NOAA_COOPS:8761724", "coops:8761724", "harmonics:noaa_coops:1",
        "user:abc", "adcirc:1", "dflowfm:1", "usgs:01646500", "ndbc:42"}) {
    INFO(text);
    CHECK_FALSE(view::parse_saved_station(text).has_value());
  }
}

TEST_CASE("a project station is never saved", "[view][saved_station]") {
  const view::StationRef project = view::ProjectStationRef{
      .layer = view::LayerId{1}, .station = 0};
  CHECK_FALSE(view::saved_station_of(project).has_value());
}

namespace {

std::vector<view::SavedStation> coops(int first, int count) {
  std::vector<view::SavedStation> out;
  for (int i = first; i < first + count; ++i) {
    auto station =
        view::parse_saved_station("noaa_coops:" + std::to_string(i));
    REQUIRE(station.has_value());
    out.push_back(*std::move(station));
  }
  return out;
}

}  // namespace

TEST_CASE("a favorite is added at the end and removed where it stands",
          "[view][saved_station][favorites]") {
  std::vector<view::SavedStation> favorites = coops(1'000'000, 3);
  const auto extra = coops(2'000'000, 1).front();
  CHECK(view::toggle_favorite(favorites, extra) ==
        view::FavoriteToggle::added);
  CHECK(favorites.back() == extra);
  CHECK(view::toggle_favorite(favorites, favorites[1]) ==
        view::FavoriteToggle::removed);
  const auto expected = coops(1'000'000, 3);
  CHECK(favorites == std::vector{expected[0], expected[2], extra});
}

TEST_CASE("favorites stop at 500, and a favorite can still be removed",
          "[view][saved_station][favorites]") {
  std::vector<view::SavedStation> favorites =
      coops(1'000'000, static_cast<int>(view::favorites_cap));
  const auto extra = coops(2'000'000, 1).front();
  CHECK(view::toggle_favorite(favorites, extra) == view::FavoriteToggle::full);
  CHECK(favorites.size() == view::favorites_cap);
  const auto first = favorites.front();
  CHECK(view::toggle_favorite(favorites, first) ==
        view::FavoriteToggle::removed);
  CHECK(view::toggle_favorite(favorites, extra) ==
        view::FavoriteToggle::added);
  CHECK(favorites.size() == view::favorites_cap);
}

TEST_CASE("recents go most recent first, each once, at most 10",
          "[view][saved_station][recents]") {
  const auto stations = coops(1'000'000, 12);
  std::vector<view::SavedStation> recents;
  for (const auto& station : stations) {
    view::record_recent(recents, station);
  }
  REQUIRE(recents.size() == view::recents_cap);
  CHECK(recents.front() == stations[11]);
  CHECK(recents.back() == stations[2]);
  // Selected again: it moves to the front, the others keep their order.
  view::record_recent(recents, stations[5]);
  CHECK(recents.size() == view::recents_cap);
  CHECK(recents[0] == stations[5]);
  CHECK(recents[1] == stations[11]);
  CHECK(std::ranges::count(recents, stations[5]) == 1);
  CHECK(recents.back() == stations[2]);
}
