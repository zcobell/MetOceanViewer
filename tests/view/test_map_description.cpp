// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The map's accessible description (mov/view/map_description.hpp;
// docs/gui-design.md §5.6): one station or several, the count unknown,
// with and without a selection.

#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <string>

#include "mov/view/map_description.hpp"

using mov::view::map_description;

TEST_CASE("the map's description counts the stations in view",
          "[view][map_description]") {
  CHECK(map_description(0, std::nullopt) == "0 stations in view");
  CHECK(map_description(1, std::nullopt) == "1 station in view");
  CHECK(map_description(12, std::nullopt) == "12 stations in view");
}

TEST_CASE("the map's description names the selected station",
          "[view][map_description]") {
  CHECK(map_description(1, "Pensacola") ==
        "1 station in view. Selected: Pensacola");
  CHECK(map_description(3, "Pensacola") ==
        "3 stations in view. Selected: Pensacola");
  // Before the first count: the selection alone, or nothing.
  CHECK(map_description(std::nullopt, "Pensacola") == "Selected: Pensacola");
  CHECK(map_description(std::nullopt, std::nullopt).empty());
}

TEST_CASE("the map's description counts the stations on the selected one",
          "[view][map_description]") {
  CHECK(map_description(3, "Pilottown", {.stations = 1}) ==
        "3 stations in view. Selected: Pilottown, 1 more station here");
  CHECK(map_description(std::nullopt, "Tampa", {.stations = 35}) ==
        "Selected: Tampa, 35 more stations here");
  CHECK(map_description(3, std::nullopt, {}) == "3 stations in view");
}

TEST_CASE("what else is here is told by its kind", "[view][marks]") {
  using mov::view::more_here;
  CHECK(more_here({}).empty());
  CHECK(more_here({.stations = 1}) == "1 more station here");
  CHECK(more_here({.marks = 1}) == "1 more mark here");
  CHECK(more_here({.marks = 2}) == "2 more marks here");
  CHECK(more_here({.stations = 1, .marks = 2}) == "3 more here");
}
