// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Data panel's network tree (mov/view/network_tree.hpp), over the
// catalog's networks and over a list in six countries of three regions and
// International.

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

/// Ten networks in the list's (identity) order, which is not the rows'.
/// Type numbers: CO-OPS 0-3, USGS 4, Queensland tides 5-6, PEGELONLINE 7,
/// Queensland rivers 8, UHSLC 9, NDBC 10-11, Kartverket 12, GeoNet 13,
/// Canada's rivers 14.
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
      {.token = "qld_tides",
       .name = "Queensland tides",
       .country = code("AU"),
       .display_rank = 1,
       .types = {TreeType{.token = "qld_tides.gauge", .label = "Tide gauges"},
                 TreeType{.token = "qld_tides.predictions",
                          .label = "Tide predictions"}}},
      {.token = "pegelonline",
       .name = "PEGELONLINE",
       .country = code("DE"),
       .display_rank = 0,
       .types = {TreeType{.token = "pegelonline.gauge",
                          .label = "Tide gauges"}}},
      {.token = "qld_rivers",
       .name = "Queensland rivers",
       .country = code("AU"),
       .display_rank = 0,
       .types = {TreeType{.token = "qld_rivers.level",
                          .label = "Water level"}}},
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
      {.token = "kartverket",
       .name = "Kartverket",
       .country = code("NO"),
       .display_rank = 0,
       .types = {TreeType{.token = "kartverket.gauge",
                          .label = "Tide gauges"}}},
      {.token = "geonet",
       .name = "GeoNet",
       .country = code("NZ"),
       .display_rank = 0,
       .types = {TreeType{.token = "geonet.gauge", .label = "Tide gauges"}}},
      {.token = "eccc",
       .name = "Environment Canada rivers",
       .country = code("CA"),
       .display_rank = 0,
       .types = {TreeType{.token = "eccc.river", .label = "River gauges"}}},
  };
}

/// The networks of `places` in world()'s order.
view::NetworkList some_of_world(std::initializer_list<std::size_t> places) {
  const view::NetworkList all = world();
  view::NetworkList some;
  some.reserve(places.size());
  for (const std::size_t n : places) {
    some.push_back(all.at(n));
  }
  return some;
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

/// The parts of the country the node's row names that the filter marks.
std::vector<std::string> country_marked(const NetworkTree& tree, NodeIndex node,
                                        std::string_view typed) {
  std::vector<std::string> out;
  for (const view::NameRange r : tree.country_marks(node, tree.filter(typed))) {
    out.push_back(tree.named_country(node).substr(r.start, r.length));
  }
  return out;
}

/// Each row as "<depth spaces><name>", with ", <country>" when the row names
/// one, " ▾" for an open group and " ▸" for a closed one, " *" when it
/// matches, and " (caption)".
std::vector<std::string> outline(const NetworkTree& tree,
                                 const std::vector<view::TreeRow>& rows) {
  std::vector<std::string> out;
  for (const view::TreeRow& row : rows) {
    std::string line(row.depth * 2, ' ');
    line += tree.name(row.node);
    if (not tree.named_country(row.node).empty()) {
      line += ", " + tree.named_country(row.node);
    }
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
  REQUIRE(tree.has_region_level());
  CHECK(tree.type_count() == 15);
  std::vector<std::string> names;
  names.reserve(tree.size());
  for (std::size_t i = 0; i < tree.size(); ++i) {
    names.push_back(std::string(tree.depth(NodeIndex{i}) * 2, ' ') +
                    tree.name(NodeIndex{i}));
  }
  // Within a region the home country first, then by country, then rank: the
  // United States, Canada; Australia's two, New Zealand; Germany, Norway.
  CHECK(names == std::vector<std::string>{"North America",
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
                                          "  Environment Canada rivers",
                                          "    River gauges",
                                          "Australia and New Zealand",
                                          "  Queensland rivers",
                                          "    Water level",
                                          "  Queensland tides",
                                          "    Tide gauges",
                                          "    Tide predictions",
                                          "  GeoNet",
                                          "    Tide gauges",
                                          "Europe",
                                          "  PEGELONLINE",
                                          "    Tide gauges",
                                          "  Kartverket",
                                          "    Tide gauges",
                                          "International",
                                          "  UHSLC",
                                          "    Tide gauges"});
  // Identity stays the list's: a node names its network's place and its
  // type number.
  CHECK(tree.node(named(tree, "Europe")) ==
        view::TreeNode{view::RegionNode{.region = view::Region::europe}});
  CHECK(tree.node(named(tree, "Queensland tides")) ==
        view::TreeNode{view::NetworkNode{.network = NetworkPlace{2}}});
  CHECK(tree.node(named(tree, "Fixed stations")) ==
        view::TreeNode{view::TypeNode{.network = NetworkPlace{6},
                                      .type = TypeNumber{11}}});
  CHECK(tree.parent(named(tree, "Buoys")) == named(tree, "NDBC"));
  CHECK_FALSE(tree.parent(NodeIndex{0}).has_value());
  const auto us = tree.types_under(NodeIndex{0});
  CHECK(std::vector<TypeNumber>(us.begin(), us.end()) ==
        types({0, 1, 2, 3, 4, 10, 11, 14}));

  const auto regions = [](const NetworkTree& of) {
    std::vector<std::string> out;
    for (std::size_t i = 0; i < of.size(); ++i) {
      if (of.depth(NodeIndex{i}) == 0) {
        out.push_back(of.name(NodeIndex{i}));
      }
    }
    return out;
  };

  // The networks of a region, in their rows' order.
  const auto networks_of = [](const NetworkTree& of, std::string_view region) {
    std::vector<std::string> out;
    for (const NodeIndex child : of.children(named(of, region))) {
      out.push_back(of.name(child));
    }
    return out;
  };

  SECTION("with no home, the regions and their countries are A to Z") {
    CHECK(networks_of(world_tree(std::nullopt), "North America") ==
          std::vector<std::string>{"Environment Canada rivers", "NOAA CO-OPS",
                                   "USGS", "NDBC"});
    CHECK(regions(world_tree(std::nullopt)) ==
          std::vector<std::string>{"Australia and New Zealand", "Europe",
                                   "North America", "International"});
  }

  SECTION("another home's region comes first, and there its own networks") {
    const NetworkTree norway = world_tree(code("NO"));
    CHECK(regions(norway) ==
          std::vector<std::string>{"Europe", "Australia and New Zealand",
                                   "North America", "International"});
    CHECK(networks_of(norway, "Europe") ==
          std::vector<std::string>{"Kartverket", "PEGELONLINE"});
    CHECK(networks_of(world_tree(code("NZ")), "Australia and New Zealand") ==
          std::vector<std::string>{"GeoNet", "Queensland rivers",
                                   "Queensland tides"});
    const NetworkTree canada = world_tree(code("CA"));
    CHECK(canada.name(NodeIndex{0}) == "North America");
    CHECK(canada.name(NodeIndex{1}) == "Environment Canada rivers");
  }

  SECTION("a home without a network brings its region first, no country") {
    const NetworkTree ireland = world_tree(code("IE"));
    CHECK(ireland.name(NodeIndex{0}) == "Europe");
    CHECK(networks_of(ireland, "Europe") ==
          std::vector<std::string>{"PEGELONLINE", "Kartverket"});
  }

  SECTION("a home in no region is no home") {
    CHECK(regions(world_tree(code("BR"))) == regions(world_tree(std::nullopt)));
  }
}

TEST_CASE("a network names its country where its region has several",
          "[view][network_tree]") {
  const NetworkTree tree = world_tree();
  const auto country = [&tree](std::string_view name) {
    return tree.named_country(named(tree, name));
  };
  CHECK(country("PEGELONLINE") == "Germany");
  CHECK(country("Kartverket") == "Norway");
  CHECK(country("GeoNet") == "New Zealand");
  CHECK(country("Queensland tides") == "Australia");
  CHECK(country("NOAA CO-OPS") == "United States");
  CHECK(country("Environment Canada rivers") == "Canada");
  CHECK(country("UHSLC").empty());
  CHECK(country("Europe").empty());
  CHECK(country("Buoys").empty());
  // One network of Europe says it too: Europe does not.
  const NetworkTree one{some_of_world({0, 7}), view::united_states, lower};
  CHECK(one.named_country(named(one, "Kartverket")) == "Norway");
  CHECK(one.named_country(named(one, "NOAA CO-OPS")) == "United States");
  // A region of one country says it: Japan.
  view::NetworkList with_japan = some_of_world({0, 7});
  with_japan.push_back({.token = "jma_tides",
                        .name = "Japan tides",
                        .country = code("JP"),
                        .display_rank = 0,
                        .types = {view::TreeType{.token = "jma_tides.gauge",
                                                 .label = "Tide gauges"}}});
  const NetworkTree asia{with_japan, code("JP"), lower};
  CHECK(asia.name(NodeIndex{0}) == "Japan");
  CHECK(asia.named_country(named(asia, "Japan tides")).empty());
  CHECK(asia.named_country(named(asia, "Kartverket")) == "Norway");
  // Not where all are of one country.
  const NetworkTree alone{some_of_world({0, 1, 6}), code("NO"), lower};
  CHECK_FALSE(alone.has_region_level());
  CHECK(alone.named_country(NodeIndex{0}).empty());
}

TEST_CASE("two countries of one region make no region level",
          "[view][network_tree]") {
  const NetworkTree tree{some_of_world({3, 7}), view::united_states, lower};
  CHECK_FALSE(tree.has_region_level());
  CHECK(outline(tree, tree.rows(all_shown(tree), {}, {})) ==
        std::vector<std::string>{"PEGELONLINE, Germany ▾", "  Tide gauges",
                                 "Kartverket, Norway ▾", "  Tide gauges"});
}

TEST_CASE("one region: no region level, the networks on top",
          "[view][network_tree]") {
  const NetworkTree tree{view::catalog_networks(), view::united_states, lower};
  CHECK_FALSE(tree.has_region_level());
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

  SECTION("at first: the home region and every network") {
    CHECK(outline(tree, tree.rows(shown, {}, {})) ==
          std::vector<std::string>{
              "North America ▾ (4 networks · 4 on)",
              "  NOAA CO-OPS, United States ▾", "    Water level",
              "    Meteorological", "    Air gap", "    Tide predictions",
              "  USGS, United States ▾", "    Stream gauges",
              "  NDBC, United States ▾", "    Buoys", "    Fixed stations",
              "  Environment Canada rivers, Canada ▾", "    River gauges",
              "Australia and New Zealand ▸ (3 networks · 3 on)",
              "Europe ▸ (2 networks · 2 on)", "International ▸ (UHSLC)"});
    CHECK(tree.default_open(named(tree, "North America")));
    CHECK_FALSE(tree.default_open(named(tree, "Europe")));
    CHECK(tree.default_open(named(tree, "Kartverket")));
    // A home in Norway opens Europe; one in no region opens none.
    const NetworkTree norway = world_tree(code("NO"));
    CHECK(norway.default_open(named(norway, "Europe")));
    CHECK_FALSE(norway.default_open(named(norway, "North America")));
    const NetworkTree brazil = world_tree(code("BR"));
    CHECK_FALSE(brazil.default_open(named(brazil, "North America")));
    CHECK_FALSE(tree.default_open(named(tree, "Buoys")));
  }

  SECTION("the user's choices, by group key") {
    CHECK(tree.group_key(named(tree, "North America")) ==
          "region:north_america");
    CHECK(tree.group_key(named(tree, "International")) ==
          "region:international");
    CHECK(tree.group_key(named(tree, "GeoNet")) == "network:geonet");
    CHECK_FALSE(tree.group_key(named(tree, "Buoys")).has_value());
    // A key of no group here changes nothing: a network that is gone, a
    // country's.
    const view::GroupStates groups{{"region:north_america", false},
                                   {"region:australia_new_zealand", true},
                                   {"country:DE", true},
                                   {"network:qld_tides", false},
                                   {"network:gone", true}};
    CHECK(outline(tree, tree.rows(shown, groups, {})) ==
          std::vector<std::string>{
              "North America ▸ (4 networks · 4 on)",
              "Australia and New Zealand ▾ (3 networks · 3 on)",
              "  Queensland rivers, Australia ▾", "    Water level",
              "  Queensland tides, Australia ▸", "  GeoNet, New Zealand ▾",
              "    Tide gauges", "Europe ▸ (2 networks · 2 on)",
              "International ▸ (UHSLC)"});
    CHECK_FALSE(tree.is_open(named(tree, "Buoys"), groups));
  }

  SECTION("Collapse all closes every group, open or not") {
    const view::GroupStates closed = tree.all_closed({{"region:europe", true}});
    CHECK(closed.size() == 14);
    CHECK(std::ranges::none_of(closed, [](const auto& g) { return g.second; }));
    CHECK(outline(tree, tree.rows(shown, closed, {})) ==
          std::vector<std::string>{
              "North America ▸ (4 networks · 4 on)",
              "Australia and New Zealand ▸ (3 networks · 3 on)",
              "Europe ▸ (2 networks · 2 on)", "International ▸ (UHSLC)"});
  }

  SECTION("* opens a row and the groups beside it") {
    const view::GroupStates all_regions =
        tree.siblings_opened(named(tree, "Europe"), {});
    CHECK(all_regions ==
          view::GroupStates{{"region:australia_new_zealand", true},
                            {"region:europe", true},
                            {"region:international", true},
                            {"region:north_america", true}});
    // A type has no group of its own; its siblings are types.
    CHECK(tree.siblings_opened(named(tree, "Buoys"), {}).empty());
    CHECK(tree.with_open(named(tree, "Buoys"), true, {}).empty());
  }
}

TEST_CASE("the captions and the eyes", "[view][network_tree]") {
  const NetworkTree tree = world_tree();
  // A first run at home in the United States: only North America's are on.
  const ShownTypes shown = tree.start_shown(all_shown(tree));
  const auto rows = tree.rows(shown, {}, {});
  // A region of several countries that is off names them, each once.
  CHECK(row_named(tree, rows, "Europe").caption == "Off · Germany, Norway");
  CHECK(row_named(tree, rows, "Australia and New Zealand").caption ==
        "Off · Australia, New Zealand");
  CHECK(row_named(tree, rows, "Europe").coverage == Coverage::none);
  CHECK(row_named(tree, rows, "International").caption == "Off · UHSLC");
  CHECK(row_named(tree, rows, "North America").coverage == Coverage::all);

  SECTION("a region with some networks on counts them") {
    const ShownTypes norway_on =
        tree.with_node(shown, named(tree, "Kartverket"), true);
    const auto now = tree.rows(norway_on, {}, {});
    CHECK(row_named(tree, now, "Europe").caption == "2 networks · 1 on");
    CHECK(row_named(tree, now, "Europe").coverage == Coverage::some);
  }

  SECTION("a type off makes its region's eye 'some'") {
    const ShownTypes buoys_off =
        tree.with_node(shown, named(tree, "Buoys"), false);
    const auto now = tree.rows(buoys_off, {}, {});
    CHECK(row_named(tree, now, "North America").coverage == Coverage::some);
    CHECK(row_named(tree, now, "North America").caption == "4 networks · 4 on");
  }

  SECTION("a region's eye flips all its networks, in every country") {
    const ShownTypes europe_on =
        tree.with_node(shown, named(tree, "Europe"), true);
    for (const TypeNumber t : types({7, 12})) {
      CHECK(europe_on.contains(t));
    }
    CHECK_FALSE(europe_on.contains(TypeNumber{13}));
    const ShownTypes us_off =
        tree.with_node(shown, named(tree, "North America"), false);
    CHECK(row_named(tree, tree.rows(us_off, {}, {}), "North America").caption ==
          "Off · United States, Canada");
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
              "North America ▾ (4 networks · 4 on)",
              "  NOAA CO-OPS, United States ▾", "    Tide predictions *",
              "Australia and New Zealand ▾ (3 networks · 3 on)",
              "  Queensland tides, Australia ▾ *", "    Tide gauges *",
              "    Tide predictions *", "  GeoNet, New Zealand ▾",
              "    Tide gauges *", "Europe ▾ (2 networks · 2 on)",
              "  PEGELONLINE, Germany ▾", "    Tide gauges *",
              "  Kartverket, Norway ▾", "    Tide gauges *",
              "International ▾ (UHSLC)", "  UHSLC ▾", "    Tide gauges *"});
    CHECK(tree.filter_caption(tree.filter("Tide")) ==
          "1 network and 7 types match");
    CHECK(tree.filter_caption(tree.filter("gauges")) ==
          "7 types match in 7 networks");
    CHECK(
        tree.summary(tree.filter("gauges")) ==
        view::FilterSummary{
            .regions = 0, .networks = 0, .types = 7, .networks_with_types = 7});
    // The groups the user had open stay so; only the matches' ancestors
    // are added.
    CHECK(tree.opened_for(tree.filter("tide"), {{"network:usgs", false}})
              .at("network:usgs") == false);
  }

  SECTION("without the opened groups, the closed ones stay closed") {
    CHECK(outline(tree, tree.rows(shown, {}, tree.filter("tide"))) ==
          std::vector<std::string>{
              "North America ▾ (4 networks · 4 on)",
              "  NOAA CO-OPS, United States ▾", "    Tide predictions *",
              "Australia and New Zealand ▸ (3 networks · 3 on)",
              "Europe ▸ (2 networks · 2 on)", "International ▸ (UHSLC)"});
  }

  SECTION("a network that matches keeps its types, as its state says") {
    CHECK(outline(tree, tree.rows(shown, {}, tree.filter("usgs"))) ==
          std::vector<std::string>{"North America ▾ (4 networks · 4 on)",
                                   "  USGS, United States ▾ *",
                                   "    Stream gauges"});
    const auto usgs = named(tree, "USGS");
    CHECK(outline(tree, tree.rows(shown, tree.with_open(usgs, false, {}),
                                  tree.filter("usgs"))) ==
          std::vector<std::string>{"North America ▾ (4 networks · 4 on)",
                                   "  USGS, United States ▸ *"});
    CHECK(tree.filter_caption(tree.filter("USGS")) == "1 network matches");
  }

  SECTION("the caption counts each kind") {
    // "at": International; the United States' three networks; Water level
    // twice, Fixed stations.
    CHECK(tree.filter_caption(tree.filter("at")) ==
          "1 region, 3 networks and 3 types match");
    CHECK(tree.filter_caption(tree.filter("Euro")) == "1 region matches");
    CHECK(tree.filter_caption(tree.filter("buoys")) ==
          "1 type matches in 1 network");
    CHECK(tree.filter_caption(tree.filter("")).empty());
  }

  SECTION("nothing matches") {
    CHECK(tree.rows(shown, {}, tree.filter("xyz")).empty());
    CHECK(tree.filter_caption(tree.filter("XYZ")) ==
          "No region, country, network or type matches “XYZ”");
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
            std::vector<std::string>{"North America ▾ (4 networks · 4 on)",
                                     "  NOAA CO-OPS, United States ▾",
                                     "    Tide predictions *"});
      CHECK(tree.filter_caption(filter) == "1 type matches in 1 network");
    }
    // Both words, on no one path.
    CHECK(tree.rows(shown, {}, tree.filter("usgs tide")).empty());
    // A network that matches does not make its types match with it.
    CHECK(tree.summary(tree.filter("united noaa")) ==
          view::FilterSummary{.networks = 1});
  }

  SECTION("a country finds its networks, a region itself") {
    const auto found = [&](std::string_view typed) {
      const view::TreeFilter filter = tree.filter(typed);
      return outline(tree,
                     tree.rows(shown, tree.opened_for(filter, {}), filter));
    };
    CHECK(found("norway") ==
          std::vector<std::string>{"Europe ▾ (2 networks · 2 on)",
                                   "  Kartverket, Norway ▾ *",
                                   "    Tide gauges"});
    CHECK(tree.filter_caption(tree.filter("norway")) == "1 network matches");
    // As the user left it: closed, until they open it.
    CHECK(found("europe") ==
          std::vector<std::string>{"Europe ▸ * (2 networks · 2 on)"});
    // Both: the region's name and the country of two of its networks.
    CHECK(tree.summary(tree.filter("australia")) ==
          view::FilterSummary{.regions = 1, .networks = 2});
    // A country's word narrows its networks' types.
    CHECK(tree.filter_caption(tree.filter("gauges germany")) ==
          "1 type matches in 1 network");
    CHECK(country_marked(tree, named(tree, "Kartverket"), "NOR") ==
          std::vector<std::string>{"Nor"});
    CHECK(marked(tree, named(tree, "Kartverket"), "norway").empty());
    CHECK(country_marked(tree, named(tree, "USGS"), "united states") ==
          std::vector<std::string>{"United", "States"});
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
    const bool north_america = t <= 4 or t == 10 or t == 11 or t == 14;
    CHECK(at_home.contains(TypeNumber{t}) == north_america);
  }
  // A type off by default stays off.
  const ShownTypes no_predictions = all.with(types({3}), false);
  CHECK_FALSE(tree.start_shown(no_predictions).contains(TypeNumber{3}));
  // The home's whole region: Germany's and Norway's for Germany, and for the
  // United Kingdom, which has no network of its own here.
  const ShownTypes europe =
      ShownTypes{std::vector<bool>(15)}.with(types({7, 12}), true);
  CHECK(world_tree(code("DE")).start_shown(all) == europe);
  CHECK(world_tree(code("GB")).start_shown(all) == europe);
  // A Canadian's is an American's.
  CHECK(world_tree(code("CA")).start_shown(all) == at_home);
  // A home in no region, in one with no network, or none: every network's
  // defaults.
  CHECK(world_tree(code("BR")).start_shown(all) == all);
  CHECK(world_tree(std::nullopt).start_shown(all) == all);
  const NetworkTree no_europe{some_of_world({0, 8}), code("DE"), lower};
  CHECK(no_europe.start_shown(all_shown(no_europe)) == all_shown(no_europe));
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
