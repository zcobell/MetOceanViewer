// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Data panel's network tree (mov/view/network_tree.hpp; decision 113),
// over the catalog's networks and over a made-up list in four countries and
// International, since v5.0's networks are all in the United States.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "mov/core/provider/station_type.hpp"
#include "mov/test/must.hpp"
#include "mov/view/country.hpp"
#include "mov/view/group_states.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/network_tree.hpp"
#include "mov/view/type_visibility.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using view::Coverage;
using view::NetworkPlace;
using view::NetworkTree;
using view::NodeIndex;
using view::ShownTypes;
using view::TypeNumber;

/// ASCII lower case: the fold, for these names.
std::string lower(std::string_view text) {
  std::string out{text};
  std::ranges::transform(out, out.begin(), [](char c) {
    return c >= 'A' and c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
  });
  return out;
}

view::CountryCode code(std::string_view letters) {
  return mov::test::must(view::CountryCode::make(letters));
}

/// Seven networks in the list's (identity) order, which is not the rows'.
/// Type numbers: CO-OPS 0-3, USGS 4, CHS 5-6, PEGELONLINE 7, ECCC 8,
/// UHSLC 9, NDBC 10-11.
view::NetworkList world() {
  using view::TreeType;
  return {
      {.token = "noaa_coops",
       .name = "NOAA CO-OPS",
       .country = view::united_states,
       .display_rank = 0,
       .types = {TreeType{.token = "noaa_coops.water_level",
                          .label = "Water level"},
                 TreeType{.token = "noaa_coops.met", .label = "Meteorological"},
                 TreeType{.token = "noaa_coops.air_gap", .label = "Air gap"},
                 TreeType{.token = "noaa_coops.predictions",
                          .label = "Tide predictions"}}},
      {.token = "usgs",
       .name = "USGS",
       .country = view::united_states,
       .display_rank = 1,
       .types = {TreeType{.token = "usgs.stream", .label = "Stream gauges"}}},
      {.token = "chs",
       .name = "CHS IWLS",
       .country = code("CA"),
       .display_rank = 1,
       .types = {TreeType{.token = "chs.gauge", .label = "Tide gauges"},
                 TreeType{.token = "chs.predictions",
                          .label = "Tide predictions"}}},
      {.token = "pegelonline",
       .name = "PEGELONLINE",
       .country = code("DE"),
       .display_rank = 0,
       .types = {TreeType{.token = "pegelonline.gauge",
                          .label = "Tide gauges"}}},
      {.token = "eccc",
       .name = "ECCC Hydrometric",
       .country = code("CA"),
       .display_rank = 0,
       .types = {TreeType{.token = "eccc.level", .label = "Water level"}}},
      {.token = "uhslc",
       .name = "UHSLC",
       .country = view::International{},
       .display_rank = 0,
       .types = {TreeType{.token = "uhslc.gauge", .label = "Tide gauges"}}},
      {.token = "ndbc",
       .name = "NDBC",
       .country = view::united_states,
       .display_rank = 2,
       .types = {TreeType{.token = "ndbc.buoy", .label = "Buoys"},
                 TreeType{.token = "ndbc.fixed", .label = "Fixed stations"}}},
  };
}

NetworkTree world_tree(
    std::optional<view::CountryCode> home = view::united_states) {
  return NetworkTree{world(), home, lower};
}

ShownTypes all_shown(const NetworkTree& tree) {
  return ShownTypes{std::vector<bool>(tree.type_count(), true)};
}

/// The node named `name`, the first in row order.
NodeIndex named(const NetworkTree& tree, std::string_view name) {
  for (std::size_t i = 0; i < tree.size(); ++i) {
    if (tree.name(NodeIndex{i}) == name) {
      return NodeIndex{i};
    }
  }
  FAIL("no node named " << name);
  return NodeIndex{0};
}

/// Type numbers.
std::vector<TypeNumber> types(std::initializer_list<std::size_t> numbers) {
  std::vector<TypeNumber> out;
  out.reserve(numbers.size());
  for (const std::size_t n : numbers) {
    out.push_back(TypeNumber{n});
  }
  return out;
}

/// The parts of the node's name the filter marks.
std::vector<std::string> marked(const NetworkTree& tree, NodeIndex node,
                                std::string_view typed) {
  std::vector<std::string> out;
  for (const view::NameRange r : tree.marks(node, tree.filter(typed))) {
    out.push_back(tree.name(node).substr(r.start, r.length));
  }
  return out;
}

/// Each row as "<depth spaces><name>", with " ▾" for an open group and
/// " ▸" for a closed one, " *" when it matches, and " (caption)".
std::vector<std::string> outline(const NetworkTree& tree,
                                 const std::vector<view::TreeRow>& rows) {
  std::vector<std::string> out;
  for (const view::TreeRow& row : rows) {
    std::string line(row.depth * 2, ' ');
    line += tree.name(row.node);
    if (row.expandable) {
      line += row.expanded ? " ▾" : " ▸";
    }
    if (row.matches) {
      line += " *";
    }
    if (not row.caption.empty()) {
      line += " (" + row.caption + ")";
    }
    out.push_back(std::move(line));
  }
  return out;
}

const view::TreeRow& row_named(const NetworkTree& tree,
                               const std::vector<view::TreeRow>& rows,
                               std::string_view name) {
  const auto found = std::ranges::find_if(
      rows, [&](const view::TreeRow& r) { return tree.name(r.node) == name; });
  REQUIRE(found != rows.end());
  return *found;
}

}  // namespace

TEST_CASE("the tree's order: home first, A to Z, International last",
          "[view][network_tree]") {
  const NetworkTree tree = world_tree();
  REQUIRE(tree.has_country_level());
  CHECK(tree.type_count() == 12);
  std::vector<std::string> names;
  names.reserve(tree.size());
  for (std::size_t i = 0; i < tree.size(); ++i) {
    names.push_back(std::string(tree.depth(NodeIndex{i}) * 2, ' ') +
                    tree.name(NodeIndex{i}));
  }
  CHECK(names == std::vector<std::string>{"United States",
                                          "  NOAA CO-OPS",
                                          "    Water level",
                                          "    Meteorological",
                                          "    Air gap",
                                          "    Tide predictions",
                                          "  USGS",
                                          "    Stream gauges",
                                          "  NDBC",
                                          "    Buoys",
                                          "    Fixed stations",
                                          "Canada",
                                          "  ECCC Hydrometric",
                                          "    Water level",
                                          "  CHS IWLS",
                                          "    Tide gauges",
                                          "    Tide predictions",
                                          "Germany",
                                          "  PEGELONLINE",
                                          "    Tide gauges",
                                          "International",
                                          "  UHSLC",
                                          "    Tide gauges"});
  // Identity stays the list's: a node names its network's place and its
  // type number.
  CHECK(tree.node(named(tree, "CHS IWLS")) ==
        view::TreeNode{view::NetworkNode{.network = NetworkPlace{2}}});
  CHECK(tree.node(named(tree, "Fixed stations")) ==
        view::TreeNode{view::TypeNode{.network = NetworkPlace{6},
                                      .type = TypeNumber{11}}});
  CHECK(tree.parent(named(tree, "Buoys")) == named(tree, "NDBC"));
  CHECK_FALSE(tree.parent(NodeIndex{0}).has_value());
  const auto us = tree.types_under(NodeIndex{0});
  CHECK(std::vector<TypeNumber>(us.begin(), us.end()) ==
        types({0, 1, 2, 3, 4, 10, 11}));

  SECTION("with no home, the countries are A to Z") {
    const NetworkTree none = world_tree(std::nullopt);
    CHECK(none.name(NodeIndex{0}) == "Canada");
    CHECK(none.name(named(none, "Germany")) == "Germany");
    CHECK(named(none, "Germany") < named(none, "United States"));
    CHECK(named(none, "United States") < named(none, "International"));
  }

  SECTION("another home comes first") {
    const NetworkTree germany = world_tree(code("DE"));
    CHECK(germany.name(NodeIndex{0}) == "Germany");
    CHECK(germany.name(NodeIndex{3}) == "Canada");
  }
}

TEST_CASE("one country: no country level, the networks on top",
          "[view][network_tree]") {
  const NetworkTree tree{view::catalog_networks(), view::united_states, lower};
  CHECK_FALSE(tree.has_country_level());
  const ShownTypes shown = view::catalog_shown(view::default_shown_types);
  CHECK(outline(tree, tree.rows(shown, {}, {})) ==
        std::vector<std::string>{
            "NOAA CO-OPS ▾", "  Water level", "  Meteorological", "  Air gap",
            "  Tide predictions", "USGS ▾", "  Stream gauges", "NDBC ▾",
            "  Buoys", "  Fixed stations"});
  // The start is today's, whatever the locale.
  CHECK(tree.start_shown(shown) == shown);
  CHECK(NetworkTree{view::catalog_networks(), code("DE"), lower}.start_shown(
            shown) == shown);

  SECTION("a collapsed network with a type off says so") {
    const auto ndbc = named(tree, "NDBC");
    const ShownTypes fixed_off =
        tree.with_node(shown, named(tree, "Fixed stations"), false);
    const auto rows = tree.rows(fixed_off, tree.with_open(ndbc, false, {}), {});
    CHECK(outline(tree, rows).back() == "NDBC ▸ (Fixed stations off)");
    CHECK(rows.back().coverage == Coverage::some);
    // Every type off: "Off".
    const auto none = tree.rows(tree.with_node(shown, ndbc, false),
                                tree.with_open(ndbc, false, {}), {});
    CHECK(outline(tree, none).back() == "NDBC ▸ (Off)");
    CHECK(none.back().coverage == Coverage::none);
    // Every type on: nothing to say.
    const auto all = tree.rows(tree.with_node(shown, ndbc, true),
                               tree.with_open(ndbc, false, {}), {});
    CHECK(outline(tree, all).back() == "NDBC ▸");
    CHECK(all.back().coverage == Coverage::all);
  }

  SECTION("an open network says nothing: its switches are in sight") {
    const auto rows = tree.rows(shown, {}, {});
    CHECK(row_named(tree, rows, "NOAA CO-OPS").caption.empty());
    CHECK(row_named(tree, rows, "NOAA CO-OPS").coverage == Coverage::some);
    CHECK(row_named(tree, rows, "Tide predictions").coverage == Coverage::none);
    CHECK(row_named(tree, rows, "Water level").coverage == Coverage::all);
  }
}

TEST_CASE("which groups are open", "[view][network_tree]") {
  const NetworkTree tree = world_tree();
  const ShownTypes shown = all_shown(tree);

  SECTION("at first: the home country and every network") {
    CHECK(outline(tree, tree.rows(shown, {}, {})) ==
          std::vector<std::string>{
              "United States ▾ (3 networks · 3 on)", "  NOAA CO-OPS ▾",
              "    Water level", "    Meteorological", "    Air gap",
              "    Tide predictions", "  USGS ▾", "    Stream gauges",
              "  NDBC ▾", "    Buoys", "    Fixed stations",
              "Canada ▸ (2 networks · 2 on)", "Germany ▸ (PEGELONLINE)",
              "International ▸ (UHSLC)"});
    CHECK(tree.default_open(named(tree, "United States")));
    CHECK_FALSE(tree.default_open(named(tree, "Canada")));
    CHECK(tree.default_open(named(tree, "CHS IWLS")));
    CHECK_FALSE(tree.default_open(named(tree, "Buoys")));
  }

  SECTION("the user's choices, by group key") {
    CHECK(tree.group_key(named(tree, "United States")) == "country:US");
    CHECK(tree.group_key(named(tree, "International")) ==
          "country:international");
    CHECK(tree.group_key(named(tree, "CHS IWLS")) == "network:chs");
    CHECK_FALSE(tree.group_key(named(tree, "Buoys")).has_value());
    const view::GroupStates groups{{"country:US", false},
                                   {"country:CA", true},
                                   {"network:chs", false},
                                   {"network:gone", true}};
    CHECK(outline(tree, tree.rows(shown, groups, {})) ==
          std::vector<std::string>{"United States ▸ (3 networks · 3 on)",
                                   "Canada ▾ (2 networks · 2 on)",
                                   "  ECCC Hydrometric ▾", "    Water level",
                                   "  CHS IWLS ▸", "Germany ▸ (PEGELONLINE)",
                                   "International ▸ (UHSLC)"});
    CHECK_FALSE(tree.is_open(named(tree, "Buoys"), groups));
  }

  SECTION("Collapse all closes every group, open or not") {
    const view::GroupStates closed = tree.all_closed({{"country:CA", true}});
    CHECK(closed.size() == 11);
    CHECK(std::ranges::none_of(closed, [](const auto& g) { return g.second; }));
    CHECK(outline(tree, tree.rows(shown, closed, {})) ==
          std::vector<std::string>{"United States ▸ (3 networks · 3 on)",
                                   "Canada ▸ (2 networks · 2 on)",
                                   "Germany ▸ (PEGELONLINE)",
                                   "International ▸ (UHSLC)"});
  }

  SECTION("* opens a row and the groups beside it") {
    const view::GroupStates all_countries =
        tree.siblings_opened(named(tree, "Germany"), {});
    CHECK(all_countries == view::GroupStates{{"country:CA", true},
                                             {"country:DE", true},
                                             {"country:US", true},
                                             {"country:international", true}});
    // A type has no group of its own; its siblings are types.
    CHECK(tree.siblings_opened(named(tree, "Buoys"), {}).empty());
    CHECK(tree.with_open(named(tree, "Buoys"), true, {}).empty());
  }
}

TEST_CASE("the captions and the eyes", "[view][network_tree]") {
  const NetworkTree tree = world_tree();
  // A first run at home in the United States: only its networks are on.
  const ShownTypes shown = tree.start_shown(all_shown(tree));
  const auto rows = tree.rows(shown, {}, {});
  CHECK(row_named(tree, rows, "Canada").caption ==
        "Off · ECCC Hydrometric, CHS IWLS");
  CHECK(row_named(tree, rows, "Canada").coverage == Coverage::none);
  CHECK(row_named(tree, rows, "Germany").caption == "Off · PEGELONLINE");
  CHECK(row_named(tree, rows, "United States").coverage == Coverage::all);

  SECTION("a country with some networks on counts them") {
    const ShownTypes chs_on =
        tree.with_node(shown, named(tree, "CHS IWLS"), true);
    const auto now = tree.rows(chs_on, {}, {});
    CHECK(row_named(tree, now, "Canada").caption == "2 networks · 1 on");
    CHECK(row_named(tree, now, "Canada").coverage == Coverage::some);
  }

  SECTION("a type off makes its country's eye 'some'") {
    const ShownTypes buoys_off =
        tree.with_node(shown, named(tree, "Buoys"), false);
    const auto now = tree.rows(buoys_off, {}, {});
    CHECK(row_named(tree, now, "United States").coverage == Coverage::some);
    CHECK(row_named(tree, now, "United States").caption == "3 networks · 3 on");
  }

  SECTION("a country's eye flips all its networks") {
    const ShownTypes canada_on =
        tree.with_node(shown, named(tree, "Canada"), true);
    for (const TypeNumber t : types({5, 6, 8})) {
      CHECK(canada_on.contains(t));
    }
    CHECK_FALSE(canada_on.contains(TypeNumber{7}));
    const ShownTypes us_off =
        tree.with_node(shown, named(tree, "United States"), false);
    CHECK(row_named(tree, tree.rows(us_off, {}, {}), "United States").caption ==
          "Off · NOAA CO-OPS, USGS, NDBC");
  }
}

TEST_CASE("the filter", "[view][network_tree]") {
  const NetworkTree tree = world_tree();
  const ShownTypes shown = all_shown(tree);

  SECTION("matches open their groups while it is there") {
    const auto rows = tree.rows(shown, tree.opened_for(tree.filter("tide"), {}),
                                tree.filter("tide"));
    CHECK(outline(tree, rows) ==
          std::vector<std::string>{
              "United States ▾ (3 networks · 3 on)", "  NOAA CO-OPS ▾",
              "    Tide predictions *", "Canada ▾ (2 networks · 2 on)",
              "  CHS IWLS ▾", "    Tide gauges *", "    Tide predictions *",
              "Germany ▾ (PEGELONLINE)", "  PEGELONLINE ▾", "    Tide gauges *",
              "International ▾ (UHSLC)", "  UHSLC ▾", "    Tide gauges *"});
    CHECK(tree.filter_caption(tree.filter("Tide")) ==
          "5 types match in 4 networks");
    CHECK(tree.summary(tree.filter("tide")) ==
          view::FilterSummary{.countries = 0,
                              .networks = 0,
                              .types = 5,
                              .networks_with_types = 4});
    // The groups the user had open stay so; only the matches' ancestors
    // are added.
    CHECK(tree.opened_for(tree.filter("tide"), {{"network:usgs", false}})
              .at("network:usgs") == false);
  }

  SECTION("without the opened groups, the closed ones stay closed") {
    CHECK(outline(tree, tree.rows(shown, {}, tree.filter("tide"))) ==
          std::vector<std::string>{
              "United States ▾ (3 networks · 3 on)", "  NOAA CO-OPS ▾",
              "    Tide predictions *", "Canada ▸ (2 networks · 2 on)",
              "Germany ▸ (PEGELONLINE)", "International ▸ (UHSLC)"});
  }

  SECTION("a network that matches keeps its types, as its state says") {
    CHECK(outline(tree, tree.rows(shown, {}, tree.filter("usgs"))) ==
          std::vector<std::string>{"United States ▾ (3 networks · 3 on)",
                                   "  USGS ▾ *", "    Stream gauges"});
    const auto usgs = named(tree, "USGS");
    CHECK(outline(tree, tree.rows(shown, tree.with_open(usgs, false, {}),
                                  tree.filter("usgs"))) ==
          std::vector<std::string>{"United States ▾ (3 networks · 3 on)",
                                   "  USGS ▸ *"});
    CHECK(tree.filter_caption(tree.filter("USGS")) == "1 network matches");
  }

  SECTION("the caption counts each kind") {
    // "at": United States, International; Water level twice, Fixed
    // stations.
    CHECK(tree.filter_caption(tree.filter("at")) ==
          "2 countries and 3 types match");
    CHECK(tree.filter_caption(tree.filter("Ger")) == "1 country matches");
    CHECK(tree.filter_caption(tree.filter("buoys")) ==
          "1 type matches in 1 network");
    CHECK(tree.filter_caption(tree.filter("")).empty());
  }

  SECTION("nothing matches") {
    CHECK(tree.rows(shown, {}, tree.filter("xyz")).empty());
    CHECK(tree.filter_caption(tree.filter("XYZ")) ==
          "No country, network or type matches “XYZ”");
    const NetworkTree us{view::catalog_networks(), view::united_states, lower};
    CHECK(us.filter_caption(us.filter("xyz")) ==
          "No network or type matches “xyz”");
  }

  SECTION("every word is somewhere on the row's path, in any order") {
    for (const char* const typed :
         {"noaa tide", "tide noaa", "  Tide   united pred"}) {
      INFO(typed);
      const view::TreeFilter filter = tree.filter(typed);
      CHECK(outline(tree, tree.rows(shown, {}, filter)) ==
            std::vector<std::string>{"United States ▾ (3 networks · 3 on)",
                                     "  NOAA CO-OPS ▾",
                                     "    Tide predictions *"});
      CHECK(tree.filter_caption(filter) == "1 type matches in 1 network");
    }
    // Both words, on no one path.
    CHECK(tree.rows(shown, {}, tree.filter("usgs tide")).empty());
    // A network that matches does not make its types match with it.
    CHECK(tree.summary(tree.filter("united noaa")) ==
          view::FilterSummary{.networks = 1});
  }

  SECTION("a text of spaces is no filter") {
    CHECK(tree.filter("  ").empty());
    CHECK(view::TreeFilter{}.empty());
    CHECK(tree.filter_caption(tree.filter(" ")).empty());
    CHECK(tree.rows(shown, {}, tree.filter(" ")) == tree.rows(shown, {}, {}));
    CHECK(tree.filter(" Tide ").typed() == "Tide");
  }

  SECTION("each word is marked where it is in the name") {
    const NodeIndex predictions = named(tree, "Tide predictions");
    CHECK(marked(tree, predictions, "noaa TIDE") ==
          std::vector<std::string>{"Tide"});
    CHECK(marked(tree, predictions, "pred tide") ==
          std::vector<std::string>{"Tide", "pred"});
    // Overlapping words make one mark.
    CHECK(marked(tree, predictions, "tide ide") ==
          std::vector<std::string>{"Tide"});
    CHECK(marked(tree, named(tree, "NOAA CO-OPS"), "noaa tide") ==
          std::vector<std::string>{"NOAA"});
    CHECK(marked(tree, predictions, "").empty());
    CHECK(marked(tree, predictions, "usgs").empty());
  }
}

TEST_CASE("the shown types a first run starts with", "[view][network_tree]") {
  const NetworkTree tree = world_tree();
  const ShownTypes all = all_shown(tree);
  const ShownTypes at_home = tree.start_shown(all);
  for (std::size_t t = 0; t < tree.type_count(); ++t) {
    INFO("type " << t);
    const bool us = t <= 4 or t >= 10;
    CHECK(at_home.contains(TypeNumber{t}) == us);
  }
  // A type off by default stays off.
  const ShownTypes no_predictions = all.with(types({3}), false);
  CHECK_FALSE(tree.start_shown(no_predictions).contains(TypeNumber{3}));
  // A home with no network, or none: every network's defaults.
  CHECK(world_tree(code("GB")).start_shown(all) == all);
  CHECK(world_tree(std::nullopt).start_shown(all) == all);
  CHECK(world_tree(code("DE")).start_shown(all) ==
        ShownTypes{std::vector<bool>{false, false, false, false, false, false,
                                     false, true, false, false, false, false}});
}

TEST_CASE("shown types by number, and the catalog's by station type",
          "[view][network_tree]") {
  CHECK_FALSE(ShownTypes{}.contains(TypeNumber{0}));
  const ShownTypes some = ShownTypes{}.with(types({2}), true);
  CHECK(some.contains(TypeNumber{2}));
  CHECK_FALSE(some.contains(TypeNumber{1}));
  CHECK(some.with(types({2}), false) ==
        ShownTypes{std::vector<bool>{false, false, false}});

  using ST = core::StationType;
  STATIC_REQUIRE(view::catalog_tree_types.front() == ST::coops_water_level);
  STATIC_REQUIRE(view::catalog_tree_types.back() == ST::ndbc_fixed);
  const core::TypeSet set{ST::coops_met, ST::ndbc_buoy};
  const ShownTypes shown = view::catalog_shown(set);
  CHECK(shown.contains(TypeNumber{1}));
  CHECK(shown.contains(TypeNumber{5}));
  CHECK_FALSE(shown.contains(TypeNumber{0}));
  CHECK(view::catalog_type_set(shown) == set);
  CHECK(view::catalog_type_set(view::catalog_shown(
            view::default_shown_types)) == view::default_shown_types);

  const view::NetworkList networks = view::catalog_networks();
  REQUIRE(networks.size() == view::network_table.size());
  CHECK(networks[0].token == "noaa_coops");
  CHECK(networks[0].types.size() == 4);
  CHECK(networks[0].types[3].label == "Tide predictions");
  CHECK(networks[2].types[1].token == "ndbc.fixed");
}
