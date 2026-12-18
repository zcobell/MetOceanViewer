// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The basemap table and resolve_basemap (mov/view/basemap.hpp).

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <optional>

#include "mov/view/basemap.hpp"
#include "mov/view/settings.hpp"

namespace view = mov::view;
using view::Basemap;

TEST_CASE("the basemap follows the theme unless the user picked one",
          "[view][basemap]") {
  // Decision 61: positron when light, dark when dark.
  STATIC_REQUIRE(view::resolve_basemap(std::nullopt, false) ==
                 Basemap::positron);
  STATIC_REQUIRE(view::resolve_basemap(std::nullopt, true) == Basemap::dark);
  // The user's pick holds in both themes.
  STATIC_REQUIRE(view::resolve_basemap(Basemap::liberty, false) ==
                 Basemap::liberty);
  STATIC_REQUIRE(view::resolve_basemap(Basemap::liberty, true) ==
                 Basemap::liberty);
  STATIC_REQUIRE(view::resolve_basemap(Basemap::dark, false) == Basemap::dark);
  STATIC_REQUIRE(view::resolve_basemap(Basemap::positron, true) ==
                 Basemap::positron);
}

TEST_CASE("each basemap is a map type, in table order", "[view][basemap]") {
  STATIC_REQUIRE(view::map_type_index(Basemap::positron) == 0);
  STATIC_REQUIRE(view::map_type_index(Basemap::dark) == 1);
  STATIC_REQUIRE(view::map_type_index(Basemap::liberty) == 2);
  STATIC_REQUIRE(std::ranges::all_of(view::every_basemap, [](Basemap b) {
    return view::basemap_table[view::map_type_index(b)].basemap == b;
  }));
}

TEST_CASE("every basemap has a token, an HTTPS style and an attribution",
          "[view][basemap]") {
  STATIC_REQUIRE(std::ranges::all_of(
      view::basemap_table, [](const view::BasemapInfo& row) {
        return not row.token.empty() and not row.name.empty() and
               row.style_url.starts_with("https://") and
               not row.attribution.empty() and
               std::ranges::count(view::basemap_table, row.token,
                                  &view::BasemapInfo::token) == 1;
      }));
  STATIC_REQUIRE(view::info(Basemap::dark).token == "dark");
  STATIC_REQUIRE(view::info(Basemap::positron).style_url ==
                 "https://tiles.openfreemap.org/styles/positron");
}

TEST_CASE("the tile cache range fits the map plugin", "[view][basemap]") {
  using view::TileCacheMiB;
  STATIC_REQUIRE(TileCacheMiB::make(64)->bytes() == 64 * 1024 * 1024);
  STATIC_REQUIRE(TileCacheMiB::make(1024)->bytes() == 1024LL * 1024 * 1024);
  // The top of the range (decision 98): the plugin reads at most 2^31 - 1.
  STATIC_REQUIRE(TileCacheMiB::max == 2047);
  STATIC_REQUIRE(TileCacheMiB::make(TileCacheMiB::max)->bytes() ==
                 2'146'435'072);
  // Nothing outside the range can be made: 2048 MiB would not fit, and a
  // negative size would wrap.
  STATIC_REQUIRE(TileCacheMiB::make(TileCacheMiB::max + 1).error() ==
                 view::ValueFault::out_of_range);
  STATIC_REQUIRE(TileCacheMiB::make(TileCacheMiB::min - 1).error() ==
                 view::ValueFault::out_of_range);
  STATIC_REQUIRE(not TileCacheMiB::make(-1).has_value());
  STATIC_REQUIRE(not TileCacheMiB::make(4096).has_value());
  STATIC_REQUIRE(view::Preferences{}.tile_cache.mib() == 1024);
}
