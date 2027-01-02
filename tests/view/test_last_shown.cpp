// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// What a click on an eye of the Data panel's network tree shows and hides
// (mov/view/last_shown.hpp).

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/test/must.hpp"
#include "mov/view/country.hpp"
#include "mov/view/last_shown.hpp"
#include "mov/view/network_tree.hpp"

namespace {

namespace view = mov::view;
using view::NodeIndex;
using view::ShownTypes;

view::NetworkList networks() {
  using view::TreeType;
  const auto norway = mov::test::must(view::CountryCode::make("NO"));
  const auto germany = mov::test::must(view::CountryCode::make("DE"));
  return {{.token = "ndbc",
           .name = "NDBC",
           .country = view::united_states,
           .display_rank = 0,
           .types = {TreeType{.token = "ndbc.buoy", .label = "Buoys"}}},
          {.token = "kartverket",
           .name = "Kartverket",
           .country = norway,
           .display_rank = 0,
           .types = {TreeType{.token = "kartverket.tide", .label = "Tides"},
                     TreeType{.token = "kartverket.met", .label = "Weather"},
                     TreeType{.token = "kartverket.predictions",
                              .label = "Predictions"}}},
          {.token = "forecast",
           .name = "Forecast",
           .country = germany,
           .display_rank = 0,
           .types = {TreeType{.token = "forecast.surge", .label = "Surge"}}}};
}

/// A tree, the types shown, and the user's clicks. By default the predictions
/// and the surge are off; at first only the United States' network is on.
struct Rig {
  void set(const ShownTypes& next) {
    last.follow(tree, shown, next);
    shown = next;
  }
  void click(std::string_view name) {
    set(last.clicked(tree, node(name), shown));
  }
  [[nodiscard]] NodeIndex node(std::string_view name) const {
    for (std::size_t i = 0; i < tree.size(); ++i) {
      if (tree.name(NodeIndex{i}) == name) {
        return NodeIndex{i};
      }
    }
    FAIL("no node " << name);
    return NodeIndex{0};
  }
  /// The names of the types shown, in the rows' order.
  [[nodiscard]] std::vector<std::string> on() const {
    std::vector<std::string> names;
    for (std::size_t i = 0; i < tree.size(); ++i) {
      const auto* const type =
          std::get_if<view::TypeNode>(&tree.node(NodeIndex{i}));
      if (type != nullptr and shown.contains(type->type)) {
        names.push_back(tree.name(NodeIndex{i}));
      }
    }
    return names;
  }

  view::NetworkTree tree{networks(), view::united_states,
                         [](std::string_view s) { return std::string{s}; }};
  ShownTypes defaults = ShownTypes{std::vector<bool>(tree.type_count(), true)}
                            .with(tree.types_under(node("Predictions")), false)
                            .with(tree.types_under(node("Surge")), false);
  ShownTypes shown = tree.start_shown(defaults);
  view::LastShown last{defaults};
};

using Names = std::vector<std::string>;

}  // namespace

TEST_CASE("a hidden region or network starts with its defaults",
          "[view][last_shown]") {
  Rig rig;
  REQUIRE(rig.on() == Names{"Buoys"});
  SECTION("a network's") {
    rig.click("Kartverket");
    CHECK(rig.on() == Names{"Buoys", "Tides", "Weather"});
  }
  SECTION("a region's, of each network") {
    rig.click("Europe");
    CHECK(rig.on() == Names{"Buoys", "Tides", "Weather"});
  }
  SECTION("all types of one that has no default") {
    rig.click("Forecast");
    CHECK(rig.on() == Names{"Buoys", "Surge"});
  }
  SECTION("a type's switch shows it, on by default or not") {
    rig.click("Predictions");
    CHECK(rig.on() == Names{"Buoys", "Predictions"});
    rig.click("Predictions");
    CHECK(rig.on() == Names{"Buoys"});
  }
}

TEST_CASE("hidden and shown again, a node has what it had",
          "[view][last_shown]") {
  Rig rig;
  rig.click("Kartverket");
  rig.click("Weather");
  REQUIRE(rig.on() == Names{"Buoys", "Tides"});

  SECTION("a network, partly shown: the click hides it") {
    rig.click("Kartverket");
    CHECK(rig.on() == Names{"Buoys"});
    rig.click("Kartverket");
    CHECK(rig.on() == Names{"Buoys", "Tides"});
  }
  SECTION("a region") {
    rig.click("Europe");
    CHECK(rig.on() == Names{"Buoys"});
    rig.click("Europe");
    CHECK(rig.on() == Names{"Buoys", "Tides"});
  }
  SECTION("a network that its region hid") {
    rig.click("Europe");
    rig.click("Kartverket");
    CHECK(rig.on() == Names{"Buoys", "Tides"});
  }
  SECTION("a region without the network hidden before it") {
    rig.click("Forecast");
    rig.click("Kartverket");
    rig.click("Europe");
    rig.click("Europe");
    CHECK(rig.on() == Names{"Buoys", "Surge"});
  }
}

TEST_CASE("a type switched by hand while its parent was hidden",
          "[view][last_shown]") {
  Rig rig;
  rig.click("Kartverket");
  rig.click("Kartverket");
  rig.click("Predictions");
  // It is all that Kartverket and Europe draw now, and what they hide.
  REQUIRE(rig.on() == Names{"Buoys", "Predictions"});
  for (const char* const parent : {"Kartverket", "Europe"}) {
    INFO(parent);
    rig.click(parent);
    CHECK(rig.on() == Names{"Buoys"});
    rig.click(parent);
    CHECK(rig.on() == Names{"Buoys", "Predictions"});
  }
}
