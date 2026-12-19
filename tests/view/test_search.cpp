// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Station search's ranking (mov/view/search.hpp; docs/gui-design.md §4.8):
// exact id, id prefix, name word prefix, name substring; ties nearest the
// map center; the top 50; and the result line's place.

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/ascii.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/station.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/view/search.hpp"
#include "mov/view/station_ref.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using view::MatchRank;

core::Location at(double lat, double lon) {
  auto made = core::Location::make({.lat = lat, .lon = lon});
  REQUIRE(made.has_value());
  return *made;
}

view::StationRef ndbc(std::string_view id) {
  auto made = core::StationId<core::provider::Ndbc>::make(id);
  REQUIRE(made.has_value());
  return view::CatalogRef<core::provider::Ndbc>{.id = *made};
}

/// An NDBC entry: folded as app folds (lower case).
/// The ref is the NDBC station `ref_id`, or `id` upper-cased.
view::SearchEntry entry(std::string id, std::string name, core::Location where,
                        std::string alias = {},
                        const std::string& ref_id = {}) {
  std::string upper = ref_id.empty() ? id : ref_id;
  for (char& c : upper) {
    c = core::ascii::to_upper(c);
  }
  return view::SearchEntry{.ref = ndbc(upper),
                           .id = std::move(id),
                           .id_alias = std::move(alias),
                           .name = std::move(name),
                           .location = where};
}

std::vector<std::string> ids_of(const std::vector<view::SearchHit>& hits) {
  std::vector<std::string> ids;
  ids.reserve(hits.size());
  for (const view::SearchHit& hit : hits) {
    ids.push_back(hit.entry->id);
  }
  return ids;
}

}  // namespace

TEST_CASE("a match ranks exact id, id prefix, word prefix, substring",
          "[view][search]") {
  const auto e = entry("gisl1", "grand isle, la (c-man)", at(29.2, -90.0));
  CHECK(view::match("gisl1", e) == MatchRank::exact_id);
  CHECK(view::match("gis", e) == MatchRank::id_prefix);
  CHECK(view::match("isle", e) == MatchRank::name_word_prefix);
  CHECK(view::match("grand isle", e) == MatchRank::name_word_prefix);
  CHECK(view::match("man", e) == MatchRank::name_word_prefix);  // after '-'
  CHECK(view::match("sle", e) == MatchRank::name_substring);
  CHECK(view::match("and", e) == MatchRank::name_substring);
  CHECK_FALSE(view::match("", e).has_value());
  CHECK_FALSE(view::match("mobile", e).has_value());
  // A query that is both an id prefix and a name word ranks as the id.
  const auto both = entry("gran1", "grand isle", at(29.2, -90.0));
  CHECK(view::match("gran", both) == MatchRank::id_prefix);
}

TEST_CASE("a later word start counts after an earlier substring",
          "[view][search]") {
  // "ort" is inside "port" first, then starts "orton".
  const auto e = entry("abcd1", "port orton", at(30.0, -88.0));
  CHECK(view::match("ort", e) == MatchRank::name_word_prefix);
}

TEST_CASE("a non-ASCII byte does not start a word", "[view][search]") {
  // "é" is two bytes; the "e" after it is inside the word.
  const auto e = entry("abcd1",
                       "b\xc3\xa9"
                       "e",
                       at(30.0, -88.0));
  CHECK(view::match("e", e) == MatchRank::name_substring);
}

TEST_CASE("an id alias matches like the id", "[view][search]") {
  const auto e = entry("usgs-01646500", "potomac river near wash, dc",
                       at(38.95, -77.13), "01646500", "ABCD1");
  CHECK(view::match("01646500", e) == MatchRank::exact_id);
  CHECK(view::match("0164", e) == MatchRank::id_prefix);
  CHECK(view::match("usgs-0164", e) == MatchRank::id_prefix);
}

TEST_CASE("results go by rank, then nearest the center, then by station",
          "[view][search]") {
  const auto center = at(30.0, -88.0);
  const view::SearchIndex near_index{std::vector{
      entry("bbbb1", "far grand", at(40.0, -70.0)),     // word, far
      entry("aaaa1", "near grand", at(30.1, -88.0)),    // word, near
      entry("grandx", "nowhere", at(10.0, 10.0)),       // id prefix
      entry("cccc1", "the grandest", at(30.0, -88.0)),  // word "grandest"
      entry("dddd1", "subgrand", at(30.0, -88.0)),      // substring
      entry("eeee1", "unrelated", at(30.0, -88.0)),     // none
  }};
  const view::SearchIndex exact_index{
      std::vector{entry("grand", "exactly", at(-30.0, 100.0))}};
  const std::array<const view::SearchIndex*, 2> indexes{&near_index,
                                                        &exact_index};
  const auto hits = view::search("grand", indexes, center);
  CHECK(ids_of(hits) == std::vector<std::string>{"grand", "grandx", "cccc1",
                                                 "aaaa1", "bbbb1", "dddd1"});
  REQUIRE(hits.size() == 6);
  CHECK(hits[0].rank == MatchRank::exact_id);
  CHECK(hits[1].rank == MatchRank::id_prefix);
  CHECK(hits[2].rank == MatchRank::name_word_prefix);
  CHECK(hits[5].rank == MatchRank::name_substring);

  SECTION("without a center, ties go by station") {
    CHECK(ids_of(view::search("grand", indexes, std::nullopt)) ==
          std::vector<std::string>{"grand", "grandx", "aaaa1", "bbbb1", "cccc1",
                                   "dddd1"});
  }
}

TEST_CASE("search keeps the best 50", "[view][search]") {
  std::vector<view::SearchEntry> entries;
  entries.reserve(120);
  const auto center = at(0.0, 0.0);
  // 120 word matches, the nearer the higher the number.
  for (int i = 0; i < 120; ++i) {
    entries.push_back(entry("s" + std::to_string(1000 + i), "station",
                            at(0.0, 0.5 * (120 - i))));
  }
  const view::SearchIndex index{std::move(entries)};
  const std::array<const view::SearchIndex*, 1> indexes{&index};
  const auto hits = view::search("station", indexes, center);
  REQUIRE(hits.size() == view::search_limit);
  CHECK(hits.front().entry->id == "s1119");
  CHECK(hits.back().entry->id == "s1070");
  CHECK(view::search("station", indexes, center, 3).size() == 3);
  CHECK(view::search("station", indexes, center, 0).empty());
  CHECK(view::search("", indexes, center).empty());
  CHECK(view::search("nothing", indexes, center).empty());
}

TEST_CASE("a result line says where the station lies from the center",
          "[view][search]") {
  const auto center = at(29.5, -90.0);
  // About 38 km due south.
  CHECK(view::from_center(center, at(29.157, -90.0),
                          core::UnitSystem::metric) == "38 km S of map center");
  CHECK(
      view::from_center(center, at(29.157, -90.0), core::UnitSystem::english) ==
      "24 mi S of map center");
  CHECK(view::from_center(center, at(30.0, -89.5), core::UnitSystem::metric) ==
        "74 km NE of map center");
  CHECK(view::from_center(center, at(29.5, -91.0), core::UnitSystem::metric) ==
        "97 km W of map center");
  CHECK(view::from_center(center, at(29.501, -90.0),
                          core::UnitSystem::metric) == "at map center");
  CHECK(view::from_center(center, center, core::UnitSystem::metric) ==
        "at map center");
}

TEST_CASE("an index keeps its entries in order", "[view][search]") {
  const view::SearchIndex empty;
  CHECK(empty.entries().empty());
  const view::SearchIndex index{std::vector{
      entry("aaaa1", "a", at(0.0, 0.0)), entry("bbbb1", "b", at(0.0, 90.0))}};
  REQUIRE(index.entries().size() == 2);
  CHECK(index.entries()[1].id == "bbbb1");
  REQUIRE(index.unit_vectors().size() == 2);
  CHECK(index.unit_vectors()[1][1] == 1.0);
}

TEST_CASE("the map's center is wrapped into one world", "[view][search]") {
  const auto center = [](double x, double y) {
    return view::center_of(core::MercatorView{
        .center_x = x, .center_y = y, .width = 1.0, .height = 1.0});
  };
  CHECK(center(0.5, 0.5).lat() == 0.0);
  CHECK(center(0.5, 0.5).lon() == 0.0);
  CHECK(center(2.75, 0.5).lon() == 90.0);
  CHECK(center(-0.25, 0.5).lon() == 90.0);
  CHECK(center(0.5, -3.0).lat() == center(0.5, 0.0).lat());
  CHECK(center(0.5, 7.0).lat() == center(0.5, 1.0).lat());
}
