// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Data panel's network tree with a country level (DataPanel.qml,
// NetworkTree.qml, NetworkTreeRow.qml; decision 113), over made-up networks
// in five countries and International, since v5.0's are all in the United
// States: the country rows, their eyes and captions, and the screenshots
// for review in build/<preset>/tests/ui/screenshots/:
// - network-tree-us.png: today's networks, NDBC collapsed with a type off;
// - network-tree-countries.png, network-tree-countries-dark.png: the
//   country tree, Canada open, a type off in a collapsed network;
// - network-tree-filter-dark.png: "tide" typed, the keyboard on a row.

#include <QAccessible>
#include <QAccessibleInterface>
#include <QByteArray>
#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QImage>
#include <QModelIndex>
#include <QObject>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QVariant>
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

namespace {

using namespace std::chrono_literals;
using mov::app::NetworkTreeListModel;
using mov::test::accessible_description;
using mov::test::item_in;
using mov::test::item_named;
using mov::test::QuickHarness;
using mov::test::require_loaded;
using mov::test::set_token_input;
using mov::test::text_item;
namespace view = mov::view;

std::string fold(std::string_view text) {
  return mov::app::fold_for_search(
      QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())));
}

view::CountryCode code(std::string_view letters) {
  return mov::test::must(view::CountryCode::make(letters));
}

/// Networks in five countries and International, as the design note's
/// mockup has them; their types are made up. The tokens of v5.0's networks
/// take their colors.
view::NetworkList world() {
  using view::TreeType;
  const auto one = [](std::string_view token, std::string_view label) {
    return std::vector{TreeType{.token = token, .label = label}};
  };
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
       .types = one("usgs.stream", "Stream gauges")},
      {.token = "ndbc",
       .name = "NDBC",
       .country = view::united_states,
       .display_rank = 2,
       .types = {TreeType{.token = "ndbc.buoy", .label = "Buoys"},
                 TreeType{.token = "ndbc.fixed", .label = "Fixed stations"}}},
      {.token = "nwps",
       .name = "NOAA NWPS",
       .country = view::united_states,
       .display_rank = 3,
       .types = one("nwps.gauge", "River gauges")},
      {.token = "bom",
       .name = "BoM Water Data Online",
       .country = code("AU"),
       .display_rank = 0,
       .types = one("bom.gauge", "Water level")},
      {.token = "eccc",
       .name = "ECCC Hydrometric",
       .country = code("CA"),
       .display_rank = 0,
       .types = one("eccc.gauge", "Water level")},
      {.token = "chs",
       .name = "CHS IWLS",
       .country = code("CA"),
       .display_rank = 1,
       .types = {TreeType{.token = "chs.gauge", .label = "Tide gauges"},
                 TreeType{.token = "chs.predictions",
                          .label = "Tide predictions"}}},
      {.token = "hubeau",
       .name = "Hub'Eau Hydrométrie",
       .country = code("FR"),
       .display_rank = 0,
       .types = one("hubeau.gauge", "River gauges")},
      {.token = "shom",
       .name = "SHOM REFMAR",
       .country = code("FR"),
       .display_rank = 1,
       .types = one("shom.gauge", "Tide gauges")},
      {.token = "pegelonline",
       .name = "PEGELONLINE",
       .country = code("DE"),
       .display_rank = 0,
       .types = one("pegelonline.gauge", "Tide gauges")},
      {.token = "uhslc",
       .name = "UHSLC",
       .country = view::International{},
       .display_rank = 0,
       .types = one("uhslc.gauge", "Tide gauges")},
      {.token = "ioc",
       .name = "IOC SLSMF",
       .country = view::International{},
       .display_rank = 1,
       .types = one("ioc.gauge", "Tide gauges")},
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
    height: 900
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

/// A tree model whose owner applies each switch at once, as StationLayers
/// does, with counts for the United States.
struct TreeRig {
  explicit TreeRig(view::NetworkList networks,
                   std::optional<view::CountryCode> home)
      : tree{std::move(networks), home, fold},
        shown{tree.start_shown(
            view::ShownTypes{std::vector<bool>(tree.type_count(), true)})},
        counts{.by_type =
                   std::vector<std::optional<std::uint32_t>>(tree.type_count()),
               .by_network = std::vector<std::optional<std::uint32_t>>(
                   tree.networks().size())},
        model{tree, shown, [this](view::ShownTypes next) {
                shown = std::move(next);
                model.update(shown, counts);
              }} {}

  [[nodiscard]] int row(const char* label) const {
    return row_labelled(model, label);
  }

  view::NetworkTree tree;
  view::ShownTypes shown;
  mov::app::TreeCounts counts;
  NetworkTreeListModel model;
  mov::app::ProjectLayerListModel projects;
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

/// Saves the window's frame once it is still (the switches' knobs and the
/// colors animate): two grabs alike, the animations' time past.
void save(QuickHarness& harness, const char* name) {
  QImage frame;
  QElapsedTimer since;
  since.start();
  REQUIRE(mov::test::drive_until(
      [&] {
        QImage next = harness.window().grabWindow();
        const bool still =
            not next.isNull() and next == frame and since.elapsed() > 500;
        frame = std::move(next);
        return still;
      },
      10s));
  const QDir dir(QStringLiteral(MOV_SCREENSHOT_DIR));
  REQUIRE(dir.mkpath(QStringLiteral(".")));
  const QString path = dir.filePath(QString::fromUtf8(name));
  REQUIRE(frame.save(path));
  WARN("Screenshot: " << path.toStdString());
}

}  // namespace

TEST_CASE("The country tree's rows", "[ui][tree]") {
  TreeRig rig{world(), view::united_states};
  QuickHarness harness;
  load_panel(harness, rig);
  CHECK(item_named(harness, "networkCount")->property("text").toString() ==
        QStringLiteral("12 networks"));
  CHECK(item_named(harness, "networkFilter")->property("placeholderText") ==
        QStringLiteral("Filter countries, networks and types"));

  // The home country first and open, its networks on; the others closed
  // and off, A to Z; International last.
  const int us = 0;
  CHECK(row_name(harness, us) ==
        QString::fromUtf8("United States, shown, 4 networks · 4 on, expanded"));
  CHECK(accessible_description(*row_item(harness, us)) ==
        QStringLiteral("level 1"));
  const int australia = rig.row("Australia");
  CHECK(row_name(harness, australia) ==
        QString::fromUtf8(
            "Australia, hidden, Off · BoM Water Data Online, collapsed"));
  CHECK(rig.row("Canada") == australia + 1);
  CHECK(rig.row("France") == australia + 2);
  CHECK(rig.row("Germany") == australia + 3);
  CHECK(rig.row("International") == australia + 4);
  // Every row 34 px high, a caption or not (decision 113), and 4 px over each
  // network and country but the first.
  CHECK(row_item(harness, us)->height() == 34.0);
  CHECK(row_item(harness, us + 1)->y() - row_item(harness, us)->y() == 34.0);
  CHECK(row_item(harness, us + 1)->height() == 38.0);
  CHECK(row_item(harness, australia)->height() == 38.0);
  // The code, and International's globe.
  CHECK(text_item(*row_item(harness, us), QStringLiteral("US")) != nullptr);
  CHECK(row_item(harness, rig.row("International"))->property("badge") ==
        QString{});

  SECTION("a country's eye shows its networks, all of them") {
    const int canada = rig.row("Canada");
    QQuickItem* const eye = item_in(*row_item(harness, canada), "eye");
    harness.click(*eye);
    // ECCC's water level, CHS's gauges and predictions.
    CHECK(rig.shown.contains(view::TypeNumber{9}));
    CHECK(rig.shown.contains(view::TypeNumber{10}));
    CHECK(rig.shown.contains(view::TypeNumber{11}));
    CHECK(row_name(harness, canada) ==
          QString::fromUtf8("Canada, shown, 2 networks · 2 on, collapsed"));
    CHECK(eye->property("checked").toBool());
    harness.click(*eye);
    CHECK_FALSE(rig.shown.contains(view::TypeNumber{9}));
  }

  SECTION("a type off: its country's eye shows 'some'") {
    rig.model.setShown(rig.row("Buoys"), false);
    CHECK(row_name(harness, us) ==
          QString::fromUtf8(
              "United States, some types shown, 4 networks · 4 on, expanded"));
    CHECK_FALSE(
        item_in(*row_item(harness, us), "eye")->property("checked").toBool());
  }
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
    rows.setShown(row_labelled(rows, "Fixed stations"), false);
    rows.setExpanded(ndbc, false);
    CHECK(row_item(harness, ndbc)->property("caption").toString() ==
          QStringLiteral("Fixed stations off"));
    save(harness, "network-tree-us.png");
  }

  SECTION("the country tree, light and dark, and filtered") {
    TreeRig rig{world(), view::united_states};
    for (std::size_t i = 0; i < rig.counts.by_type.size(); ++i) {
      rig.counts.by_type[i] =
          static_cast<std::uint32_t>(i < 8 ? 40 + 17 * i : 0);
    }
    rig.counts.by_network = {66, 1939, 138, 22, 0, 0, 0, 0, 0, 0, 0, 0};
    rig.model.update(rig.shown, rig.counts);
    QuickHarness harness;
    load_panel(harness, rig);
    rig.model.setShown(rig.row("Tide predictions"), false);
    rig.model.setShown(rig.row("Fixed stations"), false);
    rig.model.setExpanded(rig.row("USGS"), false);
    rig.model.setExpanded(rig.row("NDBC"), false);
    rig.model.setExpanded(rig.row("NOAA NWPS"), false);
    rig.model.setShown(rig.row("NOAA NWPS"), false);
    rig.model.setExpanded(rig.row("Canada"), true);
    rig.model.setShown(rig.row("Germany"), true);
    save(harness, "network-tree-countries.png");
    set_token_input(harness, "dark", true);
    save(harness, "network-tree-countries-dark.png");

    QQuickItem* const filter = item_named(harness, "networkFilter");
    filter->forceActiveFocus(Qt::TabFocusReason);
    for (const char c : std::string_view{"tide"}) {
      harness.press_key(static_cast<Qt::Key>(Qt::Key_A + (c - 'a')),
                        Qt::NoModifier, QString{QLatin1Char{c}});
    }
    harness.press_key(Qt::Key_Down);
    REQUIRE(item_named(harness, "networkTree")->hasActiveFocus());
    save(harness, "network-tree-filter-dark.png");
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
}
