// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Where the compared stations' letters stand on the map, and which one the
// pointer is on (docs/chart-design.md section 7.3).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/station.hpp"
#include "mov/view/compare_mark.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/view_scale.hpp"
#include "view_test_support.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using mov::test::view::scale_at;
using mov::test::view::Screen;
using Levels = std::vector<std::size_t>;

/// A station of its own for each number.
view::StationRef station(int number) {
  const auto id = core::StationId<core::provider::Coops>::make(
      std::to_string(8000000 + number));
  REQUIRE(id.has_value());
  return view::CatalogRef<core::provider::Coops>{.id = *id};
}

core::MercatorPoint gulf() {
  return core::to_mercator(*core::Location::make({.lat = 30.4, .lon = -87.2}));
}

}  // namespace

TEST_CASE("a letter stands up and to the right, clear of its marker",
          "[view][compare_mark]") {
  for (const view::RadiusStop& stop :
       view::radius_stops(view::MarkerKind::gauge)) {
    const view::PixelOffset at = view::compare_letter_offset(stop.radius, 0);
    CHECK(at.x == -at.y);
    // 4 px beyond the ring, which ends 5 px from the marker.
    CHECK(std::hypot(at.x, at.y) == Catch::Approx(stop.radius.value() + 5 + 4));
    // The next ones in a column above it, a disc of 18 px each.
    const view::PixelOffset third = view::compare_letter_offset(stop.radius, 2);
    CHECK(third.x == at.x);
    CHECK(third.y == Catch::Approx(at.y - 36));
  }
}

TEST_CASE("members at one place have a level each", "[view][compare_mark]") {
  // Style zoom 12, where "one place" is less than 9 px.
  const Screen screen{gulf(), scale_at(12)};
  const auto at = [&screen](double dx) { return screen.point(dx, 0); };
  CHECK(view::letter_levels({}).empty());
  CHECK(view::letter_levels(std::vector{at(0)}) == Levels{0});
  CHECK(view::letter_levels(std::vector{at(0), at(0), at(0)}) ==
        Levels{0, 1, 2});
  CHECK(view::letter_levels(std::vector{at(0), at(8.9)}) == Levels{0, 1});
  CHECK(view::letter_levels(std::vector{at(0), at(9.1)}) == Levels{0, 0});
  // The third is at the second's place and not at the first's.
  CHECK(view::letter_levels(std::vector{at(0), at(6), at(12)}) ==
        Levels{0, 1, 0});
  // Another place between two at one.
  CHECK(view::letter_levels(std::vector{at(0), at(100), at(1)}) ==
        Levels{0, 0, 1});
}

TEST_CASE("the pointer is on a letter within its disc",
          "[view][compare_mark]") {
  // Style zoom 8: a gauge of 5 px, its letter's centre 14 px away.
  const view::ViewScale scale = scale_at(8);
  const Screen screen{gulf(), scale};
  const double out = 14 / std::numbers::sqrt2;
  const std::vector<view::CompareLetter> letters{
      {.station = station(1), .place = gulf(), .level = 0},
      {.station = station(2), .place = gulf(), .level = 1}};
  const auto pick = [&](double dx, double dy) {
    return view::pick_letter(letters, screen.point(dx, dy), scale);
  };
  CHECK(pick(out, -out) == station(1));
  CHECK(pick(out + 8.9, -out) == station(1));
  CHECK_FALSE(pick(out + 9.1, -out).has_value());
  CHECK(pick(out, -out - 18) == station(2));
  // Not the station itself: that is pick's.
  CHECK_FALSE(pick(0, 0).has_value());

  // Where two overlap, the later one is on top.
  const std::vector<view::CompareLetter> neighbors{
      {.station = station(1), .place = gulf(), .level = 0},
      {.station = station(2), .place = screen.point(10, 0), .level = 0}};
  CHECK(view::pick_letter(neighbors, screen.point(out + 5, -out), scale) ==
        station(2));
  CHECK(view::pick_letter(neighbors, screen.point(out - 1, -out), scale) ==
        station(1));
}

TEST_CASE("a letter follows its marker's size with the zoom",
          "[view][compare_mark]") {
  // Between two stops: 9 px at zoom 9, 11 at 12.
  const view::ViewScale scale = scale_at(10.5);
  const Screen screen{gulf(), scale};
  const std::vector<view::CompareLetter> letters{
      {.station = station(1), .place = gulf(), .level = 0}};
  const double out = (10 + 5 + 4) / std::numbers::sqrt2;
  CHECK(view::pick_letter(letters, screen.point(out + 8.8, -out), scale)
            .has_value());
  CHECK_FALSE(view::pick_letter(letters, screen.point(out + 9.2, -out), scale)
                  .has_value());
}

TEST_CASE("a letter across the antimeridian is hit", "[view][compare_mark]") {
  const view::ViewScale scale = scale_at(8);
  const Screen screen{
      core::to_mercator(*core::Location::make({.lat = 52, .lon = 179.9999})),
      scale};
  const std::vector<view::CompareLetter> letters{
      {.station = station(1), .place = screen.point(0, 0), .level = 0}};
  const double out = 14 / std::numbers::sqrt2;
  const core::MercatorPoint pointer = screen.point(out, -out);
  REQUIRE(pointer.x() < 0.5);
  CHECK(view::pick_letter(letters, pointer, scale) == station(1));
}
