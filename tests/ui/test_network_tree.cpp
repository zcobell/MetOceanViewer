// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Data panel's network tree with its region level (DataPanel.qml,
// NetworkTree.qml, NetworkTreeRow.qml), over the networks planned for four
// regions, since today's are all in the United States: the region rows, their
// eyes, captions and keys, the country a network's row names, long names, and
// the screenshots for review in build/<preset>/tests/ui/screenshots/:
// - network-tree-us.png: today's networks, NDBC collapsed with a type off;
// - network-tree-regions.png, network-tree-regions-dark.png: every region
//   open, a type off in a collapsed network;
// - network-tree-first-run.png, network-tree-first-run-norway.png: a first
//   run in the United States and in Norway: the home region open and on, the
//   others closed and off;
// - network-tree-filter-dark.png: "tide" typed, the keyboard on a row;
// - network-tree-country-filter.png: "norway" typed.

#include <QAccessible>
#include <QAccessibleInterface>
#include <QByteArray>
#include <QColor>
#include <QModelIndex>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "control_checklist.hpp"
#include "mov/app/network_tree_list_model.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/search_fold.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/test/must.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/view/country.hpp"
#include "mov/view/network_tree.hpp"
#include "save_frame.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::NetworkTreeListModel;
using mov::test::accessible_description;
using mov::test::item_in;
using mov::test::item_named;
using mov::test::QuickHarness;
using mov::test::require_loaded;
using mov::test::set_token_input;
namespace view = mov::view;

std::string fold(std::string_view text) {
  return mov::app::fold_for_search(
      QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())));
}

view::CountryCode code(std::string_view letters) {
  return mov::test::must(view::CountryCode::make(letters));
}

/// Today's networks and those planned, in four regions; their types are made
/// up. The tokens of v5.0's networks take their colors.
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
      {.token = "ndbc",
       .name = "NDBC",
       .country = view::united_states,
       .display_rank = 2,
       .types = {TreeType{.token = "ndbc.buoy", .label = "Buoys"},
                 TreeType{.token = "ndbc.fixed", .label = "Fixed stations"}}},
      {.token = "ioos",
       .name = "IOOS",
       .country = view::united_states,
       .display_rank = 3,
       .types = {TreeType{.token = "ioos.gauge", .label = "Water level"}}},
      {.token = "uk_ea",
       .name = "Environment Agency (England)",
       .country = code("GB"),
       .display_rank = 0,
       .types = {TreeType{.token = "uk_ea.river", .label = "River gauges"},
                 TreeType{.token = "uk_ea.tide", .label = "Tide gauges"}}},
      {.token = "pegelonline",
       .name = "PEGELONLINE",
       .country = code("DE"),
       .display_rank = 0,
       .types = {TreeType{.token = "pegelonline.gauge",
                          .label = "Water level"}}},
      {.token = "kartverket",
       .name = "Kartverket",
       .country = code("NO"),
       .display_rank = 0,
       .types = {TreeType{.token = "kartverket.tide", .label = "Tide gauges"},
                 TreeType{.token = "kartverket.predictions",
                          .label = "Tide predictions"}}},
      {.token = "geonet",
       .name = "GeoNet",
       .country = code("NZ"),
       .display_rank = 0,
       .types = {TreeType{.token = "geonet.tide", .label = "Tide gauges"}}},
      {.token = "qld_rivers",
       .name = "Queensland rivers",
       .country = code("AU"),
       .display_rank = 0,
       .types = {TreeType{.token = "qld_rivers.river",
                          .label = "River gauges"}}},
      {.token = "qld_tides",
       .name = "Queensland tides",
       .country = code("AU"),
       .display_rank = 1,
       .types = {TreeType{.token = "qld_tides.tide", .label = "Tide gauges"},
                 TreeType{.token = "qld_tides.predictions",
                          .label = "Tide predictions"}}},
      {.token = "sa_water",
       .name = "South Australia",
       .country = code("AU"),
       .display_rank = 2,
       .types = {TreeType{.token = "sa_water.river", .label = "River gauges"},
                 TreeType{.token = "sa_water.tide", .label = "Tide gauges"}}},
      {.token = "vic_rivers",
       .name = "Victoria",
       .country = code("AU"),
       .display_rank = 3,
       .types = {TreeType{.token = "vic_rivers.river",
                          .label = "River gauges"}}},
      {.token = "eccc",
       .name = "Environment Canada rivers",
       .country = code("CA"),
       .display_rank = 0,
       .types = {TreeType{.token = "eccc.river", .label = "River gauges"}}},
      {.token = "jma_tides",
       .name = "Japan tides",
       .country = code("JP"),
       .display_rank = 0,
       .types = {TreeType{.token = "jma_tides.tide", .label = "Tide gauges"},
                 TreeType{.token = "jma_tides.predictions",
                          .label = "Tide predictions"}}},
  };
}

/// The panel in a window of the side panel's width, on the panel's
/// surface.
const QByteArray panel_in_window = R"(
import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

Rectangle {
    id: host
    required property NetworkTreeListModel networks
    required property ProjectLayerListModel projectLayers
    width: Tokens.sidePanelWidth
    height: 980
    color: Tokens.surfaceSolid
    DataPanel {
        objectName: "panel"
        x: Tokens.space4
        y: Tokens.space2
        width: host.width - 2 * Tokens.space4
        networks: host.networks
        projectLayers: host.projectLayers
    }
}
)";

/// The row labelled `label`, the first.
int row_labelled(const NetworkTreeListModel& rows, const char* label) {
  for (int i = 0; i < rows.rowCount(QModelIndex{}); ++i) {
    if (rows.data(rows.index(i), NetworkTreeListModel::LabelRole) ==
        QString::fromUtf8(label)) {
      return i;
    }
  }
  FAIL("no row " << label);
  return -1;
}

/// The stations of world()'s networks: each type's by type number, and each
/// network's, whose stations may be of several types.
const std::vector<std::uint32_t> type_stations{
    290, 380, 20,  3100, 13000, 900, 400, 669, 3400, 190, 740, 33,
    33,  22,  174, 49,   49,    246, 18,  617, 2622, 70,  70};
const std::vector<std::uint32_t> network_stations{
    3400, 13000, 1300, 669, 3590, 740, 33, 22, 174, 49, 264, 617, 2622, 70};

/// A tree model whose owner applies each switch at once, as StationLayers
/// does.
struct TreeRig {
  explicit TreeRig(view::NetworkList networks,
                   std::optional<view::CountryCode> home)
      : tree{std::move(networks), home, fold},
        all{std::vector<bool>(tree.type_count(), true)},
        shown{tree.start_shown(all)},
        model{tree, shown, all,
              [this](view::ShownTypes next) { apply(std::move(next)); }} {}

  [[nodiscard]] int row(const char* label) const {
    return row_labelled(model, label);
  }
  /// Shows the types under the node named `name`, the first, or hides them.
  void show(std::string_view name, bool on) {
    for (std::size_t i = 0; i < tree.size(); ++i) {
      if (tree.name(view::NodeIndex{i}) == name) {
        apply(tree.with_node(shown, view::NodeIndex{i}, on));
        return;
      }
    }
    FAIL("no node " << name);
  }
  /// Shows the type with `token`, or hides it.
  void show_type(const char* token, bool on) {
    apply(shown.with(std::array{type(token)}, on));
  }
  /// Whether the type with `token` is shown.
  [[nodiscard]] bool shows_type(const char* token) const {
    return shown.contains(type(token));
  }

  /// Counts world()'s stations, all in view, as the app does: a type's whether
  /// it is shown or not, a network's only of its shown types.
  void count_all() {
    counted = true;
    count();
    model.update(shown, counts);
  }

  view::NetworkTree tree;
  /// The types on by default: every one.
  view::ShownTypes all;
  view::ShownTypes shown;
  mov::app::TreeCounts counts;
  bool counted = false;
  NetworkTreeListModel model;
  mov::app::ProjectLayerListModel projects;

 private:
  void apply(view::ShownTypes next) {
    shown = std::move(next);
    if (counted) {
      count();
    }
    model.update(shown, counts);
  }
  [[nodiscard]] view::TypeNumber type(std::string_view token) const {
    std::size_t number = 0;
    for (const view::TreeNetwork& network : tree.networks()) {
      for (const view::TreeType& each : network.types) {
        if (each.token == token) {
          return view::TypeNumber{number};
        }
        ++number;
      }
    }
    FAIL("no type " << token);
    return view::TypeNumber{0};
  }
  void count() {
    counts.by_type.assign(type_stations.begin(), type_stations.end());
    counts.by_network.clear();
    std::size_t type = 0;
    for (std::size_t n = 0; n < network_stations.size(); ++n) {
      std::uint32_t drawn = 0;
      for (std::size_t t = 0; t < tree.networks()[n].types.size(); ++t) {
        drawn +=
            shown.contains(view::TypeNumber{type}) ? type_stations[type] : 0;
        ++type;
      }
      counts.by_network.emplace_back(std::min(drawn, network_stations[n]));
    }
  }
};

QObject& load_panel(QuickHarness& harness, TreeRig& rig) {
  QObject& root = require_loaded(harness.load_source(
      panel_in_window,
      {{QStringLiteral("networks"),
        QVariant::fromValue(static_cast<QObject*>(&rig.model))},
       {QStringLiteral("projectLayers"),
        QVariant::fromValue(static_cast<QObject*>(&rig.projects))}}));
  REQUIRE(harness.show());
  return root;
}

QQuickItem* row_item(const QuickHarness& harness, int index) {
  return item_named(harness, ("networkRow" + std::to_string(index)).c_str());
}

QString row_name(const QuickHarness& harness, int index) {
  QAccessibleInterface* const node =
      QAccessible::queryAccessibleInterface(row_item(harness, index));
  REQUIRE(node != nullptr);
  return node->text(QAccessible::Name);
}

// Points at the item until the tooltip is open. A layout still to come can
// move the row from under a pointer that stays where the item was.
bool opens_when_pointed_at(QuickHarness& harness, const QQuickItem& item,
                           const QObject& tip) {
  return mov::test::drive_until(
      [&] {
        harness.hover(item);
        return tip.property("opened").toBool();
      },
      5s);
}

}  // namespace

TEST_CASE("The region tree's heading and first rows", "[ui][tree]") {
  TreeRig rig{world(), view::united_states};
  QuickHarness harness;
  load_panel(harness, rig);
  CHECK(item_named(harness, "networkCount")->property("text").toString() ==
        QStringLiteral("14 networks"));
  CHECK(item_named(harness, "networkFilter")->property("placeholderText") ==
        QStringLiteral("Filter regions, networks and types"));
  // The home region first and open; the others closed, A to Z.
  const int home = rig.row("North America");
  const int australia = rig.row("Australia and New Zealand");
  const int europe = rig.row("Europe");
  CHECK(home == 0);
  CHECK(europe == australia + 1);
  // Every row 34 px high, a caption or not, and 4 px over each network and
  // region but the first.
  CHECK(row_item(harness, home)->height() == 34.0);
  CHECK(row_item(harness, home + 1)->y() - row_item(harness, home)->y() ==
        34.0);
  CHECK(row_item(harness, home + 1)->height() == 38.0);
  CHECK(row_item(harness, europe)->height() == 38.0);
}

TEST_CASE("What a screen reader hears of a region's row", "[ui][tree]") {
  TreeRig rig{world(), view::united_states};
  QuickHarness harness;
  load_panel(harness, rig);
  const int home = rig.row("North America");
  const int europe = rig.row("Europe");
  CHECK(row_name(harness, home) ==
        QStringLiteral("North America, shown, 5 networks, expanded"));
  CHECK(accessible_description(*row_item(harness, home)) ==
        QStringLiteral("level 1, Space hides it"));
  const QAccessibleInterface* const node =
      QAccessible::queryAccessibleInterface(row_item(harness, home));
  REQUIRE(node != nullptr);
  CHECK(node->role() == QAccessible::TreeItem);
  CHECK(row_name(harness, europe) ==
        QStringLiteral(
            "Europe, hidden, Germany, Norway, United Kingdom, collapsed"));
  rig.show("Kartverket", true);
  CHECK(row_name(harness, europe) ==
        QStringLiteral(
            "Europe, some networks shown, 1 of 3 networks, collapsed"));
  rig.show("Buoys", false);
  CHECK(
      row_name(harness, home) ==
      QStringLiteral("North America, some types shown, 5 networks, expanded"));
}

TEST_CASE("The region tree's eyes and keys", "[ui][tree]") {
  TreeRig rig{world(), view::united_states};
  QuickHarness harness;
  load_panel(harness, rig);
  const int europe = rig.row("Europe");

  SECTION("a region's eye shows its networks, all of them") {
    QQuickItem* const eye = item_in(*row_item(harness, europe), "eye");
    CHECK(eye->property("text").toString() ==
          QStringLiteral("Show the networks of Europe"));
    harness.click(*eye);
    for (const char* const type : {"uk_ea.river", "uk_ea.tide",
                                   "pegelonline.gauge", "kartverket.tide"}) {
      INFO(type);
      CHECK(rig.shows_type(type));
    }
    CHECK_FALSE(rig.shows_type("geonet.tide"));
    CHECK(eye->property("checked").toBool());
    CHECK(eye->property("text").toString() ==
          QStringLiteral("Hide the networks of Europe"));
    harness.click(*eye);
    CHECK_FALSE(rig.shows_type("uk_ea.river"));
  }

  SECTION(
      "the eye of a region that is partly shown hides it, then gives back "
      "what it showed") {
    rig.show("Europe", true);
    rig.show_type("kartverket.predictions", false);
    QQuickItem* const eye = item_in(*row_item(harness, europe), "eye");
    harness.click(*eye);
    CHECK_FALSE(rig.shows_type("kartverket.tide"));
    CHECK_FALSE(eye->property("checked").toBool());
    CHECK(accessible_description(*row_item(harness, europe)) ==
          QStringLiteral("level 1, Space shows it"));
    harness.click(*eye);
    CHECK(rig.shows_type("kartverket.tide"));
    CHECK_FALSE(rig.shows_type("kartverket.predictions"));
    CHECK_FALSE(eye->property("checked").toBool());
  }

  SECTION("a type off: its region's eye is not filled") {
    rig.show("Buoys", false);
    CHECK_FALSE(item_in(*row_item(harness, rig.row("North America")), "eye")
                    ->property("checked")
                    .toBool());
  }

  SECTION("the keys on a region's row") {
    QQuickItem* const tree = item_named(harness, "networkTree");
    tree->forceActiveFocus(Qt::TabFocusReason);
    const auto current = [tree] {
      return tree->property("currentIndex").toInt();
    };
    for (int i = 0; i < europe; ++i) {
      harness.press_key(Qt::Key_Down);
    }
    REQUIRE(current() == europe);
    harness.press_key(Qt::Key_Right);
    CHECK(rig.row("PEGELONLINE") == europe + 1);
    CHECK(current() == europe);
    harness.press_key(Qt::Key_Right);
    CHECK(current() == europe + 1);
    harness.press_key(Qt::Key_Left);  // closes PEGELONLINE
    harness.press_key(Qt::Key_Left);
    CHECK(current() == europe);
    harness.press_key(Qt::Key_Space);
    CHECK(rig.shows_type("pegelonline.gauge"));
    harness.press_key(Qt::Key_Left);
    CHECK(rig.row("Japan") == europe + 1);
  }
}

TEST_CASE("A network's row names its country where the region has several",
          "[ui][tree]") {
  TreeRig rig{world(), view::united_states};
  QuickHarness harness;
  load_panel(harness, rig);
  const auto caption = [&harness](int row) {
    const QQuickItem* const line = item_in(*row_item(harness, row), "caption");
    return line->isVisible() ? line->property("text").toString() : QString{};
  };
  rig.model.setExpanded(rig.row("Europe"), true);
  const int kartverket = rig.row("Kartverket");
  CHECK(caption(kartverket) == QStringLiteral("Norway"));
  CHECK(row_name(harness, kartverket) ==
        QStringLiteral("Kartverket, Norway, hidden, expanded"));
  CHECK(caption(rig.row("NOAA CO-OPS")) == QStringLiteral("United States"));

  // With what is off in a collapsed network after it.
  rig.model.setExpanded(kartverket, false);
  CHECK(caption(kartverket) == QString::fromUtf8("Norway · Off"));
  CHECK(row_name(harness, kartverket) ==
        QStringLiteral("Kartverket, Norway, hidden, collapsed"));
  rig.show("Kartverket", true);
  CHECK(caption(kartverket) == QStringLiteral("Norway"));

  SECTION("a caption too long for the row shows in whole when pointed at") {
    rig.count_all();
    rig.show_type("kartverket.predictions", false);
    const QQuickItem& row = *row_item(harness, kartverket);
    const auto* const whole =
        item_in(row, "name")->findChild<QObject*>("whole");
    REQUIRE(whole != nullptr);
    // Once the layout has made room for the count.
    REQUIRE(mov::test::drive_until(
        [&row] {
          return item_in(row, "caption")->property("truncated").toBool();
        },
        5s));
    CHECK(opens_when_pointed_at(harness, row, *whole));
    CHECK(whole->property("text").toString() ==
          QString::fromUtf8("Kartverket · Norway · Tide predictions off"));
  }

  SECTION("the filter finds the country and marks it") {
    rig.model.setFilter(QStringLiteral("norway"));
    const int found = rig.row("Kartverket");
    CHECK(found == 1);
    const QQuickItem& row = *row_item(harness, found);
    const QQuickItem* const mark =
        item_in(*item_in(row, "caption"), "matchMark0");
    CHECK(mark->isVisible());
    CHECK(mark->width() > 20);
    CHECK(rig.row("Europe") == 0);
  }
}

TEST_CASE("The planned networks' names fit the side panel", "[ui][tree]") {
  TreeRig rig{world(), view::united_states};
  rig.count_all();
  QuickHarness harness;
  load_panel(harness, rig);
  rig.model.expandSiblings(0);
  // A region that is off shows no count.
  for (const char* const region :
       {"Australia and New Zealand", "Europe", "Japan"}) {
    rig.show(region, true);
  }
  const int rows = rig.model.rowCount(QModelIndex{});
  REQUIRE(rows == 4 + 14 + 23);
  const auto right_edge = [](const QQuickItem& item) {
    return item.mapToScene(QPointF{item.width(), 0}).x();
  };
  const double counts_end =
      right_edge(*item_in(*row_item(harness, 0), "count"));
  for (int i = 0; i < rows; ++i) {
    const QQuickItem& row = *row_item(harness, i);
    INFO(row.property("label").toString().toStdString());
    CHECK_FALSE(item_in(row, "name")->property("truncated").toBool());
    // Once the layout has placed a count that was hidden until now.
    const QQuickItem& count = *item_in(row, "count");
    CHECK(mov::test::drive_until(
        [&] { return right_edge(count) == counts_end; }, 5s));
    CHECK(row.height() <= 38.0);
  }
}

TEST_CASE("A region that is off says what is in it, not that it draws nothing",
          "[ui][tree]") {
  TreeRig rig{world(), view::united_states};
  rig.count_all();
  QuickHarness harness;
  load_panel(harness, rig);
  rig.show("North America", false);
  for (const auto& [region, caption] :
       {std::pair{"North America", "Off · United States, Canada"},
        std::pair{"Australia and New Zealand", "Off · Australia, New Zealand"},
        std::pair{"Japan", "Off · Japan tides"},
        std::pair{"Europe", "Off · Germany, Norway, United Kingdom"}}) {
    INFO(region);
    const int at = rig.row(region);
    const QQuickItem& row = *row_item(harness, at);
    const QQuickItem* const line = item_in(row, "caption");
    CHECK(line->property("text").toString() == QString::fromUtf8(caption));
    CHECK_FALSE(item_in(row, "count")->isVisible());
    CHECK(mov::test::drive_until(
        [line] { return not line->property("truncated").toBool(); }, 5s));
    CHECK_FALSE(row_name(harness, at).contains(QStringLiteral("in view")));
  }
  // On again, it counts, for a screen reader too.
  rig.show("Europe", true);
  const int europe = rig.row("Europe");
  CHECK(item_in(*row_item(harness, europe), "count")->isVisible());
  CHECK(row_name(harness, europe) ==
        QStringLiteral("Europe, shown, 3 networks, 4,363 in view, collapsed"));
}

TEST_CASE("A region with one network does not name it twice", "[ui][tree]") {
  TreeRig rig{world(), view::united_states};
  rig.count_all();
  QuickHarness harness;
  load_panel(harness, rig);
  rig.show("Japan", true);
  const int japan = rig.row("Japan");
  const QQuickItem& row = *row_item(harness, japan);
  const QQuickItem* const line = item_in(row, "caption");
  CHECK(line->property("text").toString() == QStringLiteral("Japan tides"));
  CHECK(line->isVisible());
  rig.model.setExpanded(japan, true);
  CHECK(rig.row("Japan tides") == japan + 1);
  CHECK_FALSE(line->isVisible());
  CHECK(row_name(harness, japan) ==
        QStringLiteral("Japan, shown, 70 in view, expanded"));
}

TEST_CASE("Screenshots of the network tree", "[ui][tree][screenshot]") {
  SECTION("today's networks, one collapsed with a type off") {
    mov::app::StationLayers layers{view::united_states};
    mov::app::ProjectLayerListModel projects;
    QuickHarness harness;
    require_loaded(harness.load_source(
        panel_in_window,
        {{QStringLiteral("networks"),
          QVariant::fromValue(static_cast<QObject*>(layers.network_tree()))},
         {QStringLiteral("projectLayers"),
          QVariant::fromValue(static_cast<QObject*>(&projects))}}));
    REQUIRE(harness.show());
    NetworkTreeListModel& rows = *layers.network_tree();
    const int ndbc = row_labelled(rows, "NDBC");
    rows.clickEye(row_labelled(rows, "Fixed stations"));
    rows.setExpanded(ndbc, false);
    CHECK(row_item(harness, ndbc)->property("caption").toString() ==
          QStringLiteral("Fixed stations off"));
    mov::test::save_frame(harness, "network-tree-us.png");
  }

  SECTION("every region open, light and dark, and filtered") {
    TreeRig rig{world(), view::united_states};
    rig.count_all();
    QuickHarness harness;
    load_panel(harness, rig);
    rig.model.expandSiblings(0);
    rig.show("Europe", true);
    rig.show("Australia and New Zealand", true);
    rig.show("Japan", true);
    rig.show_type("ndbc.fixed", false);
    rig.show_type("kartverket.predictions", false);
    rig.show("Victoria", false);
    for (const char* const network :
         {"NOAA CO-OPS", "USGS", "NDBC", "IOOS", "Environment Canada rivers",
          "Environment Agency (England)", "Kartverket", "GeoNet",
          "Queensland rivers", "Queensland tides", "South Australia",
          "Victoria", "Japan tides"}) {
      rig.model.setExpanded(rig.row(network), false);
    }
    mov::test::save_frame(harness, "network-tree-regions.png");
    set_token_input(harness, "dark", true);
    mov::test::save_frame(harness, "network-tree-regions-dark.png");

    QQuickItem* const filter = item_named(harness, "networkFilter");
    filter->forceActiveFocus(Qt::TabFocusReason);
    for (const char c : std::string_view{"tide"}) {
      harness.press_key(static_cast<Qt::Key>(Qt::Key_A + (c - 'a')),
                        Qt::NoModifier, QString{QLatin1Char{c}});
    }
    harness.press_key(Qt::Key_Down);
    REQUIRE(item_named(harness, "networkTree")->hasActiveFocus());
    mov::test::save_frame(harness, "network-tree-filter-dark.png");
    rig.model.setFilter(QStringLiteral("norway"));
    set_token_input(harness, "dark", false);
    mov::test::save_frame(harness, "network-tree-country-filter.png");
  }

  SECTION("a first run in the United States, and one in Norway") {
    for (const auto& [home, name] :
         {std::pair{view::united_states, "network-tree-first-run.png"},
          std::pair{code("NO"), "network-tree-first-run-norway.png"}}) {
      TreeRig rig{world(), home};
      // The one type off by default.
      rig.show_type("noaa_coops.predictions", false);
      rig.count_all();
      QuickHarness harness;
      load_panel(harness, rig);
      mov::test::save_frame(harness, name);
    }
  }
}

TEST_CASE("A long name's mark stays inside its label", "[ui][tree]") {
  TreeRig rig{
      {{.token = "ndbc",
        .name = "A network whose name is far too long for the side panel, "
                "tide by tide",
        .country = view::united_states,
        .display_rank = 0,
        .types = {view::TreeType{.token = "ndbc.gauge", .label = "Gauges"}}}},
      view::united_states};
  QuickHarness harness;
  load_panel(harness, rig);
  const auto mark = [&harness](const char* name) -> QQuickItem& {
    return *item_in(*row_item(harness, 0), name);
  };
  // "network" is in sight, "tide" in the part the label elides.
  rig.model.setFilter(QStringLiteral("tide network"));
  REQUIRE(mark("matchMark1").parentItem() != nullptr);
  CHECK(mark("matchMark0").isVisible());
  CHECK_FALSE(mark("matchMark1").isVisible());
  CHECK(mark("matchMark0").x() + mark("matchMark0").width() <=
        mark("matchMark0").parentItem()->width());

  // Pointed at, the row shows the name in whole.
  const QQuickItem& name = mark("name");
  const auto* const whole = name.findChild<QObject*>("whole");
  REQUIRE(whole != nullptr);
  CHECK(name.property("truncated").toBool());
  CHECK(opens_when_pointed_at(harness, name, *whole));
  CHECK(whole->property("text").toString().endsWith(
      QStringLiteral("tide by tide")));
}
