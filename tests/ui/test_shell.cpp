// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The shell over the map (src/ui/qml/Shell.qml; docs/gui-design.md §6.6),
// on the composition's AppState in a scratch directory, without the map:
// Tab order across the shell, the rail and its panel, the Data tab's rows
// bound to StationLayers, the Details frame, the first-run card (its
// dismissal remembered in the settings file), and the layout in the
// narrowest window. The commands: test_shell_commands.cpp.

#include <QAccessible>
#include <QAccessibleInterface>
#include <QByteArray>
#include <QColor>
#include <QGuiApplication>
#include <QList>
#include <QMetaObject>
#include <QModelIndex>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "control_checklist.hpp"
#include "map_beside_details.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/details.hpp"
#include "mov/app/first_run.hpp"
#include "mov/app/message.hpp"
#include "mov/app/network_tree_list_model.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/query.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/app/side_panel_state.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/station_search.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/must.hpp"
#include "mov/test/pointer.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/test/type_sets.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/type_visibility.hpp"
#include "shell_rig.hpp"
#include "station_rig.hpp"

using namespace mov::test;
using mov::core::StationType;
using mov::core::provider::Coops;
using mov::test::providers::HttpRequest;

namespace {

/// The Data tab's row `index` (NetworkTreeListModel's order, as shown).
QQuickItem* network_row(const QuickHarness& harness, int index) {
  return item_named(harness, ("networkRow" + std::to_string(index)).c_str());
}

/// The index of `source`'s network row, or with `type` of that type's
/// row, among the Data tab's rows now.
int row_of(const mov::app::NetworkTreeListModel& rows,
           mov::core::DataSource source,
           std::optional<StationType> type = std::nullopt) {
  using M = mov::app::NetworkTreeListModel;
  const auto text = [](std::string_view s) {
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
  };
  const QString provider = text(mov::core::to_token(source));
  const QString token = type ? text(mov::core::to_token(*type)) : QString{};
  for (int i = 0; i < rows.rowCount(QModelIndex{}); ++i) {
    const QModelIndex at = rows.index(i);
    if (rows.data(at, M::ProviderRole) == provider and
        rows.data(at, M::TypeRole) == token) {
      return i;
    }
  }
  FAIL("no such row");
  return -1;
}

/// The index of `type`'s row.
int row_of(const mov::app::NetworkTreeListModel& rows, StationType type) {
  return row_of(rows, mov::core::source_of(type), type);
}

/// The accessible name of row `index`: what a screen reader hears.
QString row_name(const QuickHarness& harness, int index) {
  QAccessibleInterface* const node =
      QAccessible::queryAccessibleInterface(network_row(harness, index));
  REQUIRE(node != nullptr);
  return node->text(QAccessible::Name);
}

/// The switch of a type row, or the eye of a network or country row.
QQuickItem* row_control(const QQuickItem& row, const char* name) {
  auto* const control = row.findChild<QQuickItem*>(QString::fromLatin1(name));
  INFO("control " << name);
  REQUIRE(control != nullptr);
  return control;
}

/// A toast of `kind` with only a title.
mov::app::Toast plain_toast(mov::app::Toast::Kind kind, const char* title) {
  return mov::app::Toast{.kind = kind,
                         .message = {.title = QString::fromLatin1(title),
                                     .body = {},
                                     .details = {}},
                         .origin = std::nullopt};
}

/// The names Tab reaches through the shell on a first run, from the start.
const QStringList first_run_order{
    // Top row: brand card, search, global actions.
    QStringLiteral("Menu"),
    QStringLiteral("Search stations"),
    QStringLiteral("Use dark theme"),
    QStringLiteral("Help"),
    QStringLiteral("Settings"),
    // The rail: one stop, the current tab.
    QStringLiteral("Data"),
    // The Data panel.
    QStringLiteral("Hide panel"),
    QStringLiteral("Collapse all"),
    QStringLiteral("Filter networks and types"),
    // The network tree: one stop, its current row (decision 113).
    QStringLiteral("NOAA CO-OPS, some types shown, expanded"),
    QStringLiteral("Add data…"),
    // The first-run card.
    QStringLiteral("Update settings"),
    QStringLiteral("Dismiss"),
};

/// The delegate of row `index` of `list` (a ListView).
QQuickItem* row_at(QQuickItem& list, int index) {
  QQuickItem* row = nullptr;
  REQUIRE(QMetaObject::invokeMethod(
      &list, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, row), Q_ARG(int, index)));
  REQUIRE(row != nullptr);
  return row;
}

/// Has every item laid out now: a layout sizes and places its children only as
/// the window's next frame is made.
void lay_out(QuickHarness& harness) {
  REQUIRE_FALSE(harness.window().grabWindow().isNull());
}

/// Opens the drawer, as a click on its current tab does, and waits until
/// it is laid out round the panel: the shell's cases that look into the
/// panel start with it open.
void open_drawer(mov::test::ShellRig& rig) {
  rig.state().sidePanel()->setOpen(true);
  const QQuickItem* const drawer = item_named(rig.harness, "drawer");
  const QQuickItem* const panel = item_named(rig.harness, "sidePanel");
  REQUIRE(drive_until(
      [&] {
        return panel->isVisible() and
               scene_rect(*drawer).contains(scene_rect(*panel));
      },
      std::chrono::seconds{5}));
  lay_out(rig.harness);
}

/// Closes Details and waits until the card, a few frames later, is back to its
/// empty height: the next opening does not start with this station's.
void close_details(ShellRig& rig) {
  const QQuickItem* const frame = item_named(rig.harness, "detailsFrame");
  rig.state().selection()->clear();
  REQUIRE(drive_until([&] { return frame->implicitHeight() < short_card; },
                      std::chrono::seconds{5}));
}

}  // namespace

TEST_CASE("Tab goes through the shell in reading order", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  open_drawer(rig);
  const QStringList& order = first_run_order;
  const auto count = static_cast<int>(order.size());

  SECTION("forward, round to the start") {
    CHECK(tab_through(rig.harness, count + 1) ==
          order + QStringList{order.front()});
  }

  SECTION("backward from the start") {
    tab(rig.harness);
    REQUIRE(focused_name(rig.harness) == order.front());
    backtab(rig.harness);
    CHECK(focused_name(rig.harness) == order.back());
  }

  SECTION("the Details frame comes after the panel") {
    select_a_station(rig);
    const QStringList names = tab_through(rig.harness, count + 6);
    // Its header: the favorite star, Compare, Refresh, which says what it waits
    // for, then Close (Export and Expand wait for a chart).
    const auto details_at = order.indexOf(QStringLiteral("Add data…")) + 1;
    CHECK(names.at(details_at) == QStringLiteral("Favorite"));
    CHECK(names.at(details_at + 1) == QStringLiteral("Compare"));
    CHECK(names.at(details_at + 2) == QStringLiteral("Refresh"));
    CHECK(names.at(details_at + 3) == QStringLiteral("Close details"));
    // Then the Details bar (decision 118): Parameter, then Range (no
    // Datum before the CO-OPS list names the station's products).
    CHECK(names.at(details_at + 4).startsWith(QStringLiteral("Parameter")));
    CHECK(names.at(details_at + 5).startsWith(QStringLiteral("Range")));
  }

  SECTION("the toasts come last") {
    rig.state().notifications()->post(
        plain_toast(mov::app::Toast::Kind::error, "Write failed"));
    CHECK(tab_through(rig.harness, count + 2) ==
          order + QStringList{QStringLiteral("Close"), order.front()});
  }
}

TEST_CASE("The shell's accessibility tree", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  open_drawer(rig);
  // The application's name as the tests run it.
  const std::string app =
      QGuiApplication::applicationDisplayName().toStdString();
  // The search command's keys as the platform writes them: Ctrl+K, or ⌘K
  // on macOS.
  const std::string search_keys =
      command(rig, "search")->property("keysText").toString().toStdString();
  CHECK(
      rig.harness.accessibility_tree().toStdString() ==
      "Window \"\"\n"
      "  StaticText \"" +
          app +
          "\"\n"
          "  Button \"Menu\"\n"
          "  EditableText \"Search stations\"\n"
          "  Button \"Use dark theme\"\n"
          "  Button \"Help\"\n"
          "  Button \"Settings\"\n"
          "  PageTabList \"Panels\"\n"
          "    PageTab \"Data\" checked selected\n"
          "  Pane \"Data\"\n"
          "    Button \"Hide panel\"\n"
          "    Heading \"Projects\"\n"
          "    StaticText \"Bring your own data\"\n"
          "    StaticText \"Station netCDF and IMEDS files. Drop them here or "
          "anywhere on the map.\"\n"
          "    Heading \"Observation networks\"\n"
          "    StaticText \"3 networks\"\n"
          "    Button \"Collapse all\"\n"
          "    EditableText \"Filter networks and types\"\n"
          "    Tree \"Observation networks\"\n"
          "      TreeItem \"NOAA CO-OPS, some types shown, expanded\" mixed "
          "selected\n"
          "      TreeItem \"Water level, shown\" checked\n"
          "      TreeItem \"Meteorological, shown\" checked\n"
          "      TreeItem \"Air gap, shown\" checked\n"
          "      TreeItem \"Tide predictions, hidden\"\n"
          "      TreeItem \"USGS, shown, expanded\" checked\n"
          "      TreeItem \"Stream gauges, shown\" checked\n"
          "      TreeItem \"NDBC, shown, expanded\" checked\n"
          "      TreeItem \"Buoys, shown\" checked\n"
          "      TreeItem \"Fixed stations, shown\" checked\n"
          "    Button \"Add data…\"\n"
          "  Pane \"Welcome to " +
          app +
          "\"\n"
          "    StaticText \"Two ways to start. You can do both.\"\n"
          "    StaticText \"Pick a station\"\n"
          "    StaticText \"Click a gauge or buoy on the map, or search with " +
          search_keys +
          ". Its data loads in the Details panel.\"\n"
          "    StaticText \"Add your data\"\n"
          "    StaticText \"Station netCDF and IMEDS files. Drop them on the "
          "map, or use Add data in the Data tab.\"\n"
          "    StaticText \"" +
          app +
          " checks for a new version each time it starts.\"\n"
          "    Button \"Update settings\"\n"
          "    Button \"Dismiss\"\n");
}

// Decision 104: the panel is a drawer on the rail's current tab. Decision
// 120: the rail has one tab, Data, which opens and closes it.
TEST_CASE("The drawer opens on its tab and closes", "[ui][shell][drawer]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  const mov::app::SidePanelState& state = *rig.state().sidePanel();
  QObject* const rail = item_named(harness, "rail");
  QQuickItem* const data = container_item(*rail, 0);
  const QQuickItem* const drawer = item_named(harness, "drawer");
  const QQuickItem* const panel = item_named(harness, "sidePanel");
  const QQuickItem* const data_page = item_named(harness, "dataPanel");
  // Closed at first: the map has the space.
  REQUIRE_FALSE(panel->isVisible());
  const double closed_width = drawer->width();

  // One tab, Data.
  CHECK(rail->property("count").toInt() == 1);
  CHECK(harness.find_object(QStringLiteral("queryPanel")) == nullptr);

  SECTION("never on hover") {
    harness.hover(*data);
    CHECK_FALSE(panel->isVisible());
  }

  SECTION("a tab opens it, grown out of the rail, the tab joined to it") {
    harness.click(*data);
    REQUIRE(panel->isVisible());
    CHECK(state.open());
    CHECK(data_page->isVisible());
    CHECK(panel->property("title").toString() == QStringLiteral("Data"));
    // One surface: the drawer grows (at its next polish); the panel is
    // inside it.
    CHECK(drive_until([&] { return drawer->width() > closed_width; },
                      std::chrono::seconds{5}));
    const QRectF surface = scene_rect(*drawer);
    CHECK(surface.contains(scene_rect(*panel)));
    CHECK(surface.contains(scene_rect(*data)));
    // The tab is cut from the panel's surface: no tint, no seam. The strip
    // round it, the rail's column, is a step darker.
    const QQuickItem* const strip = item_named(harness, "railStrip");
    const QQuickItem* const joined = item_named(harness, "openTab");
    CHECK(strip->isVisible());
    CHECK(color_of(*strip) == token_color(harness, "railStrip"));
    CHECK(color_of(*joined) == token_color(harness, "surfaceSolid"));
    const QRectF tab = scene_rect(*data);
    CHECK(scene_rect(*joined).topLeft() == tab.topLeft());
    CHECK(scene_rect(*joined).bottom() == tab.bottom());
    CHECK(scene_rect(*joined).right() == scene_rect(*panel).left());
    CHECK(scene_rect(*strip).right() == scene_rect(*panel).left());
    const auto* const background =
        data->findChild<QQuickItem*>(QStringLiteral("railTabBackground"));
    REQUIRE(background != nullptr);
    CHECK(color_of(*background).alpha() == 0);
    CHECK(icon_of(harness, *data, "database")->property("filled").toBool());
    // The title and Hide panel are level with the tab, to half a pixel.
    lay_out(harness);
    const auto level = [&](const char* name) {
      return std::abs(scene_rect(*item_named(harness, name)).center().y() -
                      tab.center().y()) <= 0.5;
    };
    CHECK(level("panelTitle"));
    CHECK(level("hidePanelButton"));
  }

  SECTION("open, it runs the full height, whatever its groups do") {
    harness.click(*data);
    const double bottom = rig.shell().property("height").toDouble() -
                          token(harness, "space4").toDouble();
    const QQuickItem* const add = item_named(harness, "addDataButton");
    REQUIRE(drive_until([&] { return scene_rect(*drawer).bottom() == bottom; },
                        std::chrono::seconds{5}));
    lay_out(harness);
    const double before = scene_rect(*add).top();
    harness.click(*item_named(harness, "collapseAllButton"));
    lay_out(harness);
    CHECK(scene_rect(*drawer).bottom() == bottom);
    CHECK(scene_rect(*add).top() == before);
  }

  SECTION("closed, its tab is a plain button") {
    const auto plain = [&] {
      return not icon_of(harness, *data, "database")
                     ->property("filled")
                     .toBool() and
             color_of(*icon_of(harness, *data, "database")) ==
                 token_color(harness, "textSecondary") and
             color_of(*part(*data, "background")).alpha() == 0;
    };
    CHECK(plain());
    CHECK_FALSE(item_named(harness, "railStrip")->isVisible());
    harness.click(*data);
    CHECK_FALSE(plain());
    harness.click(*data);
    CHECK(plain());
  }

  SECTION("the current tab closes it") {
    harness.click(*data);
    harness.click(*data);
    CHECK_FALSE(panel->isVisible());
    CHECK_FALSE(state.open());
    CHECK(drive_until([&] { return drawer->width() == closed_width; },
                      std::chrono::seconds{5}));
  }

  SECTION("Esc inside it closes it; the focus goes to the current tab") {
    harness.click(*data);
    tab_to(harness, *item_named(harness, "hidePanelButton"));
    harness.press_key(Qt::Key_Escape);
    CHECK_FALSE(panel->isVisible());
    CHECK(data->hasActiveFocus());
  }

  SECTION("Hide panel gives the focus to the current tab, ring shown") {
    harness.click(*data);
    tab_to(harness, *item_named(harness, "hidePanelButton"));
    harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    CHECK_FALSE(panel->isVisible());
    CHECK(data->hasActiveFocus());
    CHECK(data->property("visualFocus").toBool());
  }
}

TEST_CASE("The drawer's open state is remembered by the next start",
          "[ui][shell][drawer]") {
  const ScratchDir dir;
  {
    ShellRig rig{dir.path()};
    rig.harness.click(*container_item(*item_named(rig.harness, "rail"), 0));
    REQUIRE(rig.state().sidePanel()->open());
  }
  {
    ShellRig next{dir.path()};
    CHECK(item_named(next.harness, "sidePanel")->isVisible());
    next.harness.click(*item_named(next.harness, "hidePanelButton"));
  }
  const ShellRig last{dir.path()};
  CHECK_FALSE(item_named(last.harness, "sidePanel")->isVisible());
}

TEST_CASE("Add data has a line over it while the list goes on under it",
          "[ui][shell][drawer]") {
  const ScratchDir dir;
  ShellRig rig{dir.path(), ShellWindow::narrowest};
  open_drawer(rig);
  QuickHarness& harness = rig.harness;
  const QQuickItem* const line = item_named(harness, "footerLine");
  // At the least window the groups do not fit.
  CHECK(
      drive_until([&] { return line->isVisible(); }, std::chrono::seconds{5}));
  tab_to(harness, *item_named(harness, "networkTree"));
  harness.press_key(Qt::Key_End);
  CHECK_FALSE(line->isVisible());
  // Its mark is in the margin, clear of the switches.
  const QQuickItem* const mark = item_named(harness, "scrollMark");
  CHECK(scene_rect(*mark).left() >=
        scene_rect(*item_named(harness, "networkFilter")).right());
  // The filter is above what shows now: Tab back to it scrolls up.
  backtab(harness);
  backtab(harness);
  CHECK(line->isVisible());
}

// A type's name starts under its network's, and every count ends at one edge,
// left of an eye or of a switch.
TEST_CASE("The Data tab has one column of names and one of counts",
          "[ui][shell][tree]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  open_drawer(rig);
  QuickHarness& harness = rig.harness;
  mov::app::StationLayers& layers = *rig.state().stationLayers();
  layers.install<Coops>(four_coops_layer());
  layers.set_count_box(degrees(-90.0, -84.0, 31.0, 29.0));
  const mov::app::NetworkTreeListModel& rows = *layers.network_tree();
  const QQuickItem& network =
      *network_row(harness, row_of(rows, mov::core::DataSource::noaa_coops));
  const QQuickItem& type =
      *network_row(harness, row_of(rows, StationType::coops_water_level));
  const QQuickItem& last =
      *network_row(harness, row_of(rows, StationType::coops_predictions));
  const QQuickItem& next =
      *network_row(harness, row_of(rows, mov::core::DataSource::usgs));
  const auto box = [](const QQuickItem& row, const char* name) {
    return scene_rect(*item_in(row, name));
  };
  REQUIRE(drive_until([&] { return box(type, "count").width() > 0; },
                      std::chrono::seconds{5}));
  CHECK(box(type, "name").left() == box(network, "name").left());
  CHECK(box(type, "count").right() == box(network, "count").right());
  // The eye is over the switches' middle.
  CHECK(box(network, "eye").center().x() ==
        box(type, "typeSwitch").center().x());
  // Rows are 34 px apart, networks 4 px more.
  const auto top = [&box](const QQuickItem& row) {
    return box(row, "rowArea").top();
  };
  const double pitch = token(harness, "controlHeight").toDouble();
  CHECK(top(type) - top(network) == pitch);
  CHECK(top(next) - top(last) == pitch + token(harness, "space1").toDouble());
}

TEST_CASE("The drop zone is a dashed hint", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  open_drawer(rig);
  const QQuickItem* const zone = item_named(rig.harness, "dropZone");
  CHECK(drive_until([&] { return zone->height() == 84.0; },
                    std::chrono::seconds{5}));
  const QQuickItem* const outline = item_in(*zone, "dashedOutline");
  CHECK(color_of(*outline) == token_color(rig.harness, "outlineControl"));
}

TEST_CASE("The Data tab's rows show StationLayers and switch its types",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  open_drawer(rig);
  QuickHarness& harness = rig.harness;
  mov::app::StationLayers& layers = *rig.state().stationLayers();
  const mov::app::NetworkTreeListModel& rows = *layers.network_tree();
  using mov::core::DataSource;
  const int coops = row_of(rows, DataSource::noaa_coops);
  const int coops_water_level = row_of(rows, StationType::coops_water_level);
  const int coops_predictions = row_of(rows, StationType::coops_predictions);
  const auto count_text = [&harness](int row) {
    return network_row(harness, row)->property("countText").toString();
  };

  // No layer and no view yet: no counts.
  CHECK(count_text(coops).isEmpty());
  CHECK(count_text(coops_water_level).isEmpty());

  // The CO-OPS layer, counted in a box round the Gulf coast's three
  // stations (Pensacola, Dauphin Island, Panama City; New York's air gap
  // station is outside).
  layers.install<Coops>(four_coops_layer());
  layers.set_count_box(degrees(-90.0, -84.0, 31.0, 29.0));
  CHECK(count_text(coops_water_level) == QStringLiteral("2 in view"));
  CHECK(count_text(row_of(rows, StationType::coops_met)) ==
        QStringLiteral("1 in view"));
  CHECK(count_text(row_of(rows, StationType::coops_air_gap)) ==
        QStringLiteral("0 in view"));
  // Off by default (decision 70), counted all the same.
  CHECK(count_text(coops_predictions) == QStringLiteral("1 in view"));
  // Drawn: the shown types' stations, each once.
  CHECK(count_text(coops) == QStringLiteral("2 in view"));
  // The others have no layer yet.
  CHECK(count_text(row_of(rows, DataSource::usgs)).isEmpty());
  CHECK(count_text(row_of(rows, DataSource::ndbc)).isEmpty());

  QQuickItem* const coops_eye =
      row_control(*network_row(harness, coops), "eye");
  QQuickItem* const predictions =
      row_control(*network_row(harness, coops_predictions), "typeSwitch");
  // Some CO-OPS types are shown, not all.
  CHECK_FALSE(coops_eye->property("checked").toBool());
  CHECK(coops_eye->property("glyph") ==
        QVariant{icon_glyph(harness, "visibility")});
  // The glyph says it, an outline here, and no tile does.
  const auto filled = [coops_eye] {
    CHECK(color_of(*part(*coops_eye, "background")).alpha() == 0);
    return part(*coops_eye, "contentItem")->property("filled").toBool();
  };
  CHECK_FALSE(filled());
  CHECK(row_name(harness, coops) ==
        QStringLiteral("NOAA CO-OPS, some types shown, 2 in view, expanded"));
  CHECK(row_name(harness, coops_predictions) ==
        QStringLiteral("Tide predictions, hidden, 1 in view"));
  CHECK(accessible_description(*network_row(harness, coops_predictions)) ==
        QStringLiteral("level 2"));

  SECTION("a type's switch shows its type") {
    harness.click(*predictions);
    CHECK(layers.shown().contains(StationType::coops_predictions));
    CHECK(predictions->property("checked").toBool());
    // All CO-OPS types now: the eye is on, and Panama City is drawn.
    CHECK(coops_eye->property("checked").toBool());
    CHECK(filled());
    CHECK(count_text(coops) == QStringLiteral("3 in view"));
    harness.click(*predictions);
    CHECK_FALSE(layers.shown().contains(StationType::coops_predictions));
    CHECK_FALSE(predictions->property("checked").toBool());
  }

  SECTION("a network's eye shows all its types, then none") {
    harness.click(*coops_eye);
    CHECK((layers.shown() & mov::test::types_of(DataSource::noaa_coops)) ==
          mov::test::types_of(DataSource::noaa_coops));
    CHECK(coops_eye->property("checked").toBool());
    harness.click(*coops_eye);
    CHECK(
        (layers.shown() & mov::test::types_of(DataSource::noaa_coops)).empty());
    CHECK_FALSE(coops_eye->property("checked").toBool());
    CHECK_FALSE(filled());
    CHECK(coops_eye->property("glyph") ==
          QVariant{icon_glyph(harness, "visibility_off")});
    CHECK_FALSE(
        row_control(*network_row(harness, coops_water_level), "typeSwitch")
            ->property("checked")
            .toBool());
    CHECK(count_text(coops) == QStringLiteral("0 in view"));
    // A click on the eye neither opens nor closes the row.
    CHECK(network_row(harness, coops)->property("expanded").toBool());
  }

  SECTION("a change made elsewhere reaches the rows") {
    layers.set_shown(mov::core::TypeSet{});
    CHECK_FALSE(
        row_control(*network_row(harness, coops_water_level), "typeSwitch")
            ->property("checked")
            .toBool());
    CHECK_FALSE(coops_eye->property("checked").toBool());
  }

  SECTION("a click on a row opens or closes it") {
    harness.click(*item_in(*network_row(harness, coops), "chevron"));
    CHECK_FALSE(network_row(harness, coops)->property("expanded").toBool());
    CHECK(rows.rowCount(QModelIndex{}) == 6);
    // Closed with a type off: its caption says so (decision 113).
    CHECK(network_row(harness, coops)->property("caption").toString() ==
          QStringLiteral("Tide predictions off"));
    CHECK(item_in(*network_row(harness, coops), "caption")->isVisible());
    harness.click(*item_in(*network_row(harness, coops), "chevron"));
    CHECK(rows.rowCount(QModelIndex{}) == 10);
  }
}

// Decision 113: the tree is one Tab stop with a tree's keys.
TEST_CASE("The network tree's keys", "[ui][shell][tree]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  open_drawer(rig);
  QuickHarness& harness = rig.harness;
  mov::app::StationLayers& layers = *rig.state().stationLayers();
  const mov::app::NetworkTreeListModel& rows = *layers.network_tree();
  QQuickItem* const tree = item_named(harness, "networkTree");
  QQuickItem* const filter = item_named(harness, "networkFilter");
  tab_to(harness, *tree);
  const auto current = [tree] {
    return tree->property("currentIndex").toInt();
  };
  const auto key = [&harness](Qt::Key k, const char* text = "") {
    harness.press_key(k, Qt::NoModifier, QString::fromUtf8(text));
  };
  REQUIRE(current() == 0);
  // The current row has the focus, and the ring: Tab brought it.
  CHECK(network_row(harness, 0)->hasActiveFocus());
  CHECK(focus_ring_shown(*network_row(harness, 0)));

  SECTION("up and down, home and end") {
    key(Qt::Key_Down);
    CHECK(current() == 1);
    CHECK(focused_name(harness) == QStringLiteral("Water level, shown"));
    key(Qt::Key_End);
    CHECK(current() == 9);
    key(Qt::Key_Down);
    CHECK(current() == 9);
    key(Qt::Key_Home);
    CHECK(current() == 0);
    key(Qt::Key_Up);
    CHECK(current() == 0);
  }

  SECTION("left closes, then goes to the parent; right opens, then goes in") {
    key(Qt::Key_Down);
    key(Qt::Key_Left);
    CHECK(current() == 0);
    key(Qt::Key_Left);
    CHECK_FALSE(network_row(harness, 0)->property("expanded").toBool());
    CHECK(rows.rowCount(QModelIndex{}) == 6);
    CHECK(focused_name(harness) ==
          QStringLiteral("NOAA CO-OPS, some types shown, Tide predictions "
                         "off, collapsed"));
    // The rows after it moved up; the current row stays on CO-OPS.
    CHECK(current() == 0);
    key(Qt::Key_Right);
    CHECK(rows.rowCount(QModelIndex{}) == 10);
    key(Qt::Key_Right);
    CHECK(current() == 1);
    // Enter closes the group of the row it is on, from the row.
    key(Qt::Key_Up);
    key(Qt::Key_Return);
    CHECK(rows.rowCount(QModelIndex{}) == 6);
    key(Qt::Key_Enter);
    CHECK(rows.rowCount(QModelIndex{}) == 10);
  }

  SECTION("a group closed above the current row keeps it") {
    key(Qt::Key_End);
    REQUIRE(current() == 9);  // Fixed stations
    rig.state().stationLayers()->network_tree()->setExpanded(0, false);
    CHECK(current() == 5);
    CHECK(focused_name(harness) == QStringLiteral("Fixed stations, shown"));
  }

  SECTION("space shows and hides the row's types") {
    const int predictions = row_of(rows, StationType::coops_predictions);
    for (int i = 0; i < predictions; ++i) {
      key(Qt::Key_Down);
    }
    key(Qt::Key_Space, " ");
    CHECK(layers.shown().contains(StationType::coops_predictions));
    key(Qt::Key_Space, " ");
    CHECK_FALSE(layers.shown().contains(StationType::coops_predictions));
    key(Qt::Key_Home);
    key(Qt::Key_Space, " ");
    CHECK((layers.shown() &
           mov::test::types_of(mov::core::DataSource::noaa_coops)) ==
          mov::test::types_of(mov::core::DataSource::noaa_coops));
  }

  SECTION("* opens the row's group and the ones beside it") {
    rig.state().stationLayers()->network_tree()->collapseAll();
    CHECK(rows.rowCount(QModelIndex{}) == 3);
    key(Qt::Key_Asterisk, "*");
    CHECK(rows.rowCount(QModelIndex{}) == 10);
  }

  SECTION("a printable key goes to the filter") {
    key(Qt::Key_Y, "y");
    CHECK(filter->hasActiveFocus());
    CHECK(filter->property("text").toString() == QStringLiteral("y"));
    CHECK(rows.filter() == QStringLiteral("y"));
    // Buoys, under NDBC.
    CHECK(rows.rowCount(QModelIndex{}) == 2);
    // Down goes into the list, onto the first match.
    key(Qt::Key_Down);
    CHECK(tree->hasActiveFocus());
    CHECK(current() == 1);
    // Esc in the list clears the filter; every row is back.
    key(Qt::Key_Escape);
    CHECK(rows.filter().isEmpty());
    CHECK(filter->property("text").toString().isEmpty());
    CHECK(rows.rowCount(QModelIndex{}) == 10);
    CHECK(item_named(harness, "sidePanel")->isVisible());
  }

  SECTION("a key that types a control character is not the filter's") {
    key(Qt::Key_Delete, "\x7f");
    CHECK(filter->property("text").toString().isEmpty());
    CHECK(tree->hasActiveFocus());
    CHECK(rows.rowCount(QModelIndex{}) == 10);
  }

  SECTION("AltGr, which Windows reports as Ctrl+Alt, types into the filter") {
    harness.press_key(Qt::Key_Y, Qt::ControlModifier | Qt::AltModifier,
                      QStringLiteral("y"));
    CHECK(filter->property("text").toString() == QStringLiteral("y"));
  }

  SECTION("when the current row goes, its group's row has the focus") {
    const int buoys = row_of(rows, StationType::ndbc_buoy);
    for (int i = 0; i < buoys; ++i) {
      key(Qt::Key_Down);
    }
    REQUIRE(network_row(harness, buoys)->hasActiveFocus());
    rig.state().stationLayers()->network_tree()->setExpanded(buoys - 1, false);
    CHECK(current() == buoys - 1);
    CHECK(network_row(harness, buoys - 1)->hasActiveFocus());
    key(Qt::Key_Home);
    CHECK(network_row(harness, 0)->hasActiveFocus());
  }

  SECTION("a screen reader's actions show, open and close") {
    const auto actions = [&harness](int row) {
      QAccessibleInterface* const node =
          QAccessible::queryAccessibleInterface(network_row(harness, row));
      REQUIRE(node != nullptr);
      REQUIRE(node->actionInterface() != nullptr);
      return node->actionInterface();
    };
    const QString& toggle = QAccessibleActionInterface::toggleAction();
    const QString& press = QAccessibleActionInterface::pressAction();
    CHECK(actions(0)->actionNames().contains(toggle));
    CHECK(actions(0)->actionNames().contains(press));
    actions(0)->doAction(toggle);
    CHECK(layers.shown().contains(StationType::coops_predictions));
    // A group's press opens or closes it; a type's flips its switch.
    actions(1)->doAction(press);
    CHECK_FALSE(layers.shown().contains(StationType::coops_water_level));
    actions(0)->doAction(press);
    CHECK(rows.rowCount(QModelIndex{}) == 6);
  }

  SECTION("a click makes the row current, without the ring") {
    harness.click(*item_in(*network_row(harness, 7), "rowArea"));
    CHECK(current() == 7);
    CHECK(tree->hasActiveFocus());
    CHECK_FALSE(focus_ring_shown(*network_row(harness, 7)));
    // NDBC closed.
    CHECK(rows.rowCount(QModelIndex{}) == 8);
  }
}

TEST_CASE("The network filter, its caption and Collapse all",
          "[ui][shell][tree]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  open_drawer(rig);
  QuickHarness& harness = rig.harness;
  mov::app::NetworkTreeListModel& rows =
      *rig.state().stationLayers()->network_tree();
  QQuickItem* const filter = item_named(harness, "networkFilter");
  QQuickItem* const caption = item_named(harness, "filterCaption");
  QQuickItem* const count = item_named(harness, "networkCount");
  CHECK_FALSE(caption->isVisible());
  CHECK(count->property("text").toString() == QStringLiteral("3 networks"));
  // NDBC closed by the user, before filtering.
  rows.setExpanded(row_of(rows, mov::core::DataSource::ndbc), false);
  tab_to(harness, *filter);
  for (const char c : std::string_view{"tide"}) {
    harness.press_key(static_cast<Qt::Key>(Qt::Key_A + (c - 'a')),
                      Qt::NoModifier, QString{QLatin1Char{c}});
  }
  CHECK(rows.filter() == QStringLiteral("tide"));
  CHECK(caption->isVisible());
  CHECK(caption->property("text").toString() ==
        QString::fromUtf8("1 type matches in 1 network\n↓ moves into the "
                          "list · Esc clears"));
  CHECK(count->property("text").toString() == QStringLiteral("filtered"));
  CHECK(rows.rowCount(QModelIndex{}) == 2);
  // The match is marked.
  CHECK(item_in(*network_row(harness, 1), "matchMark0")->isVisible());

  SECTION("Esc clears it and gives back the open state") {
    harness.press_key(Qt::Key_Escape);
    CHECK(rows.filter().isEmpty());
    CHECK_FALSE(caption->isVisible());
    CHECK(rows.rowCount(QModelIndex{}) == 8);
  }

  SECTION("nothing matches: a Clear button") {
    harness.press_key(Qt::Key_X, Qt::NoModifier, QStringLiteral("x"));
    CHECK(rows.rowCount(QModelIndex{}) == 0);
    CHECK(caption->property("text").toString() ==
          QString::fromUtf8("No network or type matches “tidex”"));
    QQuickItem* const clear = item_named(harness, "clearFilterButton");
    REQUIRE(clear->isVisible());
    // The tree, empty, is no Tab stop.
    CHECK_FALSE(item_named(harness, "networkTree")->activeFocusOnTab());
    harness.click(*clear);
    CHECK(rows.filter().isEmpty());
    CHECK(filter->hasActiveFocus());
    // The rows came back into an empty tree: its first one is current, and
    // the keys work.
    harness.press_key(Qt::Key_Down);
    CHECK(
        item_named(harness, "networkTree")->property("currentIndex").toInt() ==
        0);
    CHECK(network_row(harness, 0)->hasActiveFocus());
    harness.press_key(Qt::Key_Down);
    CHECK(network_row(harness, 1)->hasActiveFocus());
  }

  SECTION("nothing matches, then a shorter text does") {
    harness.press_key(Qt::Key_X, Qt::NoModifier, QStringLiteral("x"));
    REQUIRE(rows.rowCount(QModelIndex{}) == 0);
    harness.press_key(Qt::Key_Backspace);
    REQUIRE(rows.rowCount(QModelIndex{}) == 2);
    CHECK(
        item_named(harness, "networkTree")->property("currentIndex").toInt() ==
        0);
    // Tab, not Down, which would look for the first match.
    tab(harness);
    CHECK(network_row(harness, 0)->hasActiveFocus());
  }

  SECTION("words match along the path, in any order") {
    for (const char* const typed :
         {"noaa tide", "tide noaa", "  TIDE co-ops "}) {
      INFO(typed);
      rows.setFilter(QString::fromUtf8(typed));
      CHECK(rows.rowCount(QModelIndex{}) == 2);
      CHECK_FALSE(rows.nothingMatches());
    }
    rows.setFilter(QStringLiteral("usgs tide"));
    CHECK(rows.nothingMatches());
  }

  SECTION("Collapse all") {
    harness.press_key(Qt::Key_Escape);
    harness.click(*item_named(harness, "collapseAllButton"));
    CHECK(rows.rowCount(QModelIndex{}) == 3);
  }
}

TEST_CASE("The filter field holds no more than a name could",
          "[ui][shell][tree]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  open_drawer(rig);
  CHECK(item_named(rig.harness, "networkFilter")
            ->property("maximumLength")
            .toInt() == 100);
}

TEST_CASE("The network tree's open groups are remembered by the next start",
          "[ui][shell][tree]") {
  const ScratchDir dir;
  {
    ShellRig rig{dir.path()};
    rig.state().stationLayers()->network_tree()->collapseAll();
  }
  ShellRig next{dir.path()};
  CHECK(next.state().stationLayers()->network_tree()->rowCount(QModelIndex{}) ==
        3);
}

// Decision 122.
TEST_CASE("The networks and types switched on are remembered by the next start",
          "[ui][shell][tree]") {
  const ScratchDir dir;
  const mov::core::TypeSet chosen{StationType::coops_predictions,
                                  StationType::usgs_stream};
  {
    ShellRig rig{dir.path()};
    CHECK(rig.state().stationLayers()->shown() ==
          mov::view::default_shown_types);
    rig.state().stationLayers()->set_shown(chosen);
  }
  ShellRig next{dir.path()};
  CHECK(next.state().stationLayers()->shown() == chosen);
}

TEST_CASE("The Details frame shows while a station is selected",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  const QQuickItem* const frame = item_named(harness, "detailsFrame");
  CHECK_FALSE(frame->isVisible());
  select_a_station(rig);
  REQUIRE(frame->isVisible());
  // Its content slot holds what the Shell put in it.
  CHECK(item_named(harness, "detailsPanel")->isVisible());
  // Its height leaves the map controls free (§5.6).
  CHECK(frame->y() + frame->height() <=
        rig.shell().property("height").toDouble() -
            token(harness, "detailsBottomClearance").toDouble());
  const mov::app::Selection& selection = *rig.state().selection();
  QQuickItem* const close = item_named(harness, "detailsCloseButton");

  SECTION("Close clears the selection; the focus goes to the map") {
    tab_to(harness, *close);
    harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    CHECK_FALSE(selection.active());
    CHECK_FALSE(frame->isVisible());
    CHECK(item_named(harness, "fallback")->hasActiveFocus());
  }

  SECTION(
      "cleared elsewhere with the focus inside, the focus goes to the "
      "map") {
    tab_to(harness, *close);
    rig.state().selection()->clear();
    CHECK_FALSE(frame->isVisible());
    CHECK(item_named(harness, "fallback")->hasActiveFocus());
  }

  SECTION("cleared elsewhere with the focus outside, the focus stays") {
    QQuickItem* const search = item_named(harness, "searchField");
    tab_to(harness, *search);
    rig.state().selection()->clear();
    CHECK(search->hasActiveFocus());
  }
}

TEST_CASE("The first-run card shows on a first run, clear of the side panel",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  open_drawer(rig);
  const QQuickItem* const card = item_named(rig.harness, "firstRunCard");
  REQUIRE(card->isVisible());
  CHECK(item_named(rig.harness, "updateNote")->isVisible());
  const QQuickItem* const panel = item_named(rig.harness, "sidePanel");
  REQUIRE(panel->isVisible());
  CHECK(scene_rect(*card).left() >= scene_rect(*panel).right());
}

TEST_CASE("The first-run card's update link opens Settings at updates",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  rig.harness.click(*item_named(rig.harness, "updateSettingsButton"));
  QObject* const settings = popup_named(rig.harness, "settingsDialog");
  REQUIRE(wait_until_opened(*settings));
  CHECK(settings->property("section").toString() == QStringLiteral("updates"));
}

TEST_CASE("Dismiss hides the first-run card; the focus goes to the map",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  QQuickItem* const dismiss = item_named(harness, "dismissButton");
  tab_to(harness, *dismiss);
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  CHECK_FALSE(item_named(harness, "firstRunCard")->isVisible());
  CHECK_FALSE(rig.state().firstRun()->shown());
  CHECK(item_named(harness, "fallback")->hasActiveFocus());
}

TEST_CASE("A dismissal is remembered by the next start", "[ui][shell]") {
  const ScratchDir dir;
  {
    ShellRig rig{dir.path()};
    rig.harness.click(*item_named(rig.harness, "dismissButton"));
    REQUIRE_FALSE(rig.state().firstRun()->shown());
  }
  // The composition wrote the settings file as it shut down.
  const ShellRig next{dir.path()};
  CHECK_FALSE(item_named(next.harness, "firstRunCard")->isVisible());
}

TEST_CASE("Help shows a dismissed first-run card, which stays dismissed",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  rig.state().firstRun()->dismiss();
  const QQuickItem* const card = item_named(harness, "firstRunCard");
  REQUIRE_FALSE(card->isVisible());
  QObject* const help = popup_named(harness, "helpMenu");
  open_from_keyboard(harness, *item_named(harness, "helpButton"), *help);
  harness.press_key(Qt::Key_Down);  // Show welcome card
  harness.press_key(Qt::Key_Return);
  CHECK(card->isVisible());
  harness.click(*item_named(harness, "dismissButton"));
  CHECK_FALSE(card->isVisible());
  CHECK_FALSE(rig.state().firstRun()->shown());
}

TEST_CASE("The first-run card's update note shows only while the check is on",
          "[ui][shell]") {
  const ScratchDir dir;
  write_bytes(dir / "settings.ini", "[updates]\nenabled=false\n");
  const ShellRig rig{dir.path()};
  CHECK(item_named(rig.harness, "firstRunCard")->isVisible());
  CHECK_FALSE(item_named(rig.harness, "updateNote")->isVisible());
}

// The card hides, not dismissed, while Details leaves it no room, and
// returns when Details closes.
TEST_CASE("The first-run card waits while Details has its place",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QQuickItem* const card = item_named(rig.harness, "firstRunCard");
  QQuickItem* const frame = item_named(rig.harness, "detailsFrame");
  // Details as tall as G10c's content makes it.
  REQUIRE(frame->setProperty("implicitHeight", 2000));
  select_a_station(rig);
  REQUIRE(frame->isVisible());
  CHECK_FALSE(card->isVisible());
  CHECK(rig.state().firstRun()->shown());
  rig.state().selection()->clear();
  CHECK(card->isVisible());
}

// docs/chart-design.md §7.1, at the least window: the card takes the
// controls' corner and ends above the attribution, so that the chart's
// time axis, 459 px below the card's top, is in its viewport.
TEST_CASE("A tall Details card takes the map controls' corner", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path(), ShellWindow::narrowest};
  QuickHarness& harness = rig.harness;
  QQuickItem* const frame = item_named(harness, "detailsFrame");
  select_a_station(rig);
  REQUIRE(frame->isVisible());
  REQUIRE(frame->setProperty("implicitHeight", two_pane_card));
  const double height = rig.shell().property("height").toDouble();
  const double inset = rig.shell().property("mapBottomInset").toDouble();
  const double gap = token(harness, "space2").toDouble();
  const QRectF card = scene_rect(*frame);
  CHECK(card.bottom() == height - inset - gap);
  const auto* const content =
      frame->property("contentItem").value<QQuickItem*>();
  REQUIRE(content != nullptr);
  REQUIRE(drive_until(
      [&] {
        return scene_rect(*content).bottom() ==
               card.bottom() - token(harness, "space5").toDouble();
      },
      std::chrono::seconds{5}));
  CHECK(scene_rect(*content).bottom() - card.top() > 459);
  CHECK(layout_number(rig, "controlsLeft") <
        card.left() - token(harness, "mapControlsWidth").toDouble());
}

// The controls beside the card move at most once per opening: with real
// data the card grows from its loading part to the chart, and nothing asks
// for more than it ends with.
TEST_CASE("With real data the controls move once per opening", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path(), ShellWindow::narrowest,
               mov::test::providers::answer};
  rig.state().stationLayers()->install<Coops>(four_coops_layer());
  for (int opening = 1; opening <= 2; ++opening) {
    INFO("opening " << opening);
    open_chart(rig, "8729840");
    CHECK(rig.counter("asideMoves") == (2 * opening) - 1);
    close_details(rig);
    CHECK(rig.counter("asideMoves") == 2 * opening);
  }
}

// docs/chart-design.md §7.1: the card without scrolling, with the real chart.
TEST_CASE("The chart's time axis is inside the card in the narrowest window",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path(), ShellWindow::narrowest,
               mov::test::providers::answer};
  rig.state().stationLayers()->install<Coops>(four_coops_layer());
  open_chart(rig, "8729840");
  const auto* const viewport = item_named(rig.harness, "detailsFrame")
                                   ->property("contentItem")
                                   .value<QQuickItem*>();
  REQUIRE(viewport != nullptr);
  const QRectF axis = scene_rect(*item_named(rig.harness, "timeAxis"));
  CHECK(axis.height() > 0);
  CHECK(axis.bottom() <= scene_rect(*viewport).bottom());
}

TEST_CASE("The keyboard on the chart scrolls the card to it, a press does not",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path(), ShellWindow::narrowest,
               mov::test::providers::answer};
  // Lower than the application's window: there the chart shows whole.
  REQUIRE(rig.shell().setProperty("height", 480));
  rig.state().stationLayers()->install<Coops>(four_coops_layer());
  open_chart(rig, "8729840");
  QuickHarness& harness = rig.harness;
  QQuickItem* const chart = item_named(harness, "detailsChart");
  const QQuickItem* scroller = chart;
  while (scroller != nullptr and not scroller->inherits("QQuickFlickable")) {
    scroller = scroller->parentItem();
  }
  REQUIRE(scroller != nullptr);
  REQUIRE(scroller->property("interactive").toBool());
  const auto scrolled = [scroller] {
    return scroller->property("contentY").toDouble();
  };
  REQUIRE(scrolled() == 0.0);
  const auto shown_whole = [&] {
    return scene_rect(*chart).bottom() <= scene_rect(*scroller).bottom();
  };
  REQUIRE_FALSE(shown_whole());

  const QRectF plots = scene_rect(*item_named(harness, "chartGestures"));
  harness.click(QPointF{plots.center().x(), plots.top() + 10.0});
  REQUIRE(chart->hasActiveFocus());
  CHECK(scrolled() == 0.0);

  chart->setFocus(false);
  chart->forceActiveFocus(Qt::TabFocusReason);
  CHECK(scrolled() > 0.0);
  CHECK(shown_whole());
}

// Of what the pointer does over the chart the card keeps the wheel and a drag
// up or down: it scrolls (docs/chart-design.md §7.1, Q3).
TEST_CASE("Over the chart the card still scrolls, and a drag across pans",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path(), ShellWindow::narrowest,
               mov::test::providers::answer};
  rig.state().stationLayers()->install<Coops>(four_coops_layer());
  open_chart(rig, "8729840");
  QuickHarness& harness = rig.harness;
  const QQuickItem* scroller = item_named(harness, "detailsChart");
  while (scroller != nullptr and not scroller->inherits("QQuickFlickable")) {
    scroller = scroller->parentItem();
  }
  REQUIRE(scroller != nullptr);
  REQUIRE(scroller->property("interactive").toBool());
  const auto scrolled = [scroller] {
    return scroller->property("contentY").toDouble();
  };
  mov::app::Chart& chart = *rig.state().details()->chart();
  const auto start = [&chart] {
    return mov::test::must(chart.viewport()).window().begin();
  };
  const auto length = [&chart] {
    const mov::core::TimeRange window =
        mov::test::must(chart.viewport()).window();
    return window.end() - window.begin();
  };
  const auto center = [&harness] {
    return scene_rect(*item_named(harness, "chartGestures")).center();
  };
  mov::test::Pointer& hand = harness.pointer();

  // Down first, so that a turn or a drag either way would move the card.
  hand.wheel(center(), -120);
  REQUIRE(
      drive_until([&] { return scrolled() > 0.0; }, std::chrono::seconds{5}));
  REQUIRE(drive_until([&] { return not scroller->property("moving").toBool(); },
                      std::chrono::seconds{5}));
  const double down = scrolled();

  const auto whole = length();
  hand.wheel(center(), 120, Qt::ControlModifier);
  REQUIRE(
      drive_until([&] { return length() < whole; }, std::chrono::seconds{5}));
  CHECK(scrolled() == down);
  chart.zoomAt(0.5, 0.25);

  // Once it pans across, it goes on so, up or down.
  const mov::core::Time before = start();
  hand.hover(center());
  hand.press(center());
  const QPointF from = center();
  for (int px = 4; px <= 40; px += 4) {
    hand.drag_to(from + QPointF{static_cast<double>(px), 0.0});
  }
  for (int px = 4; px <= 40; px += 4) {
    hand.drag_to(from + QPointF{40.0, static_cast<double>(px)});
  }
  hand.release(from + QPointF{40.0, 40.0});
  CHECK(start() < before);
  CHECK(scrolled() == down);

  // Up or down from the start is the card's.
  harness.press(center());  // holds the window
  harness.release(center());
  const mov::core::Time panned = start();
  hand.drag(center(), {2.0, 30.0});
  REQUIRE(
      drive_until([&] { return scrolled() < down; }, std::chrono::seconds{5}));
  CHECK(start() == panned);
}

// In a window with room for the card with one pane over the controls, but not
// with two.
TEST_CASE("Residual moves the map's controls once", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path(), ShellWindow::usual, mov::test::providers::answer};
  REQUIRE(rig.shell().setProperty("height", 900));
  rig.state().stationLayers()->install<Coops>(four_coops_layer(
      R"({"id":"8729840","name":"Pensacola","lon":-87.2112,"lat":30.4044,"coops":{"observed":["six_minute"],"predictions":"any_interval"}},
{"id":"8729108","name":"Panama City","lon":-85.6669,"lat":30.1523,"coops":{"predictions":"any_interval"}})"));
  open_chart(rig, "8729840");
  const QQuickItem* const frame = item_named(rig.harness, "detailsFrame");
  const double one_pane = frame->implicitHeight();
  CHECK(rig.counter("asideMoves") == 0);

  mov::app::SeriesListModel& series = *rig.state().details()->series();
  REQUIRE(series.rowCount({}) == 3);
  const auto show_residual = [&](bool shown) {
    series.setVisible(2, shown);
    REQUIRE(drive_until(
        [&] { return (frame->implicitHeight() > one_pane) == shown; },
        std::chrono::seconds{5}));
  };
  show_residual(true);
  const double two_panes = frame->implicitHeight();
  CHECK(rig.counter("asideMoves") == 1);
  const double controls = layout_number(rig, "controlsLeft");
  show_residual(false);
  show_residual(true);
  CHECK(frame->implicitHeight() == two_panes);
  CHECK(layout_number(rig, "neededHeight") == two_panes);
  CHECK(layout_number(rig, "controlsLeft") == controls);
  CHECK(rig.counter("asideMoves") == 1);

  // The next station's card does not start with this one's two panes.
  close_details(rig);
  CHECK(rig.counter("asideMoves") == 2);
  open_chart(rig, "8729108");
  CHECK(layout_number(rig, "neededHeight") <= one_pane);
  CHECK(rig.counter("asideMoves") == 2);
}

// The controls stay aside after the card has shrunk under them: the
// first-run card has no room there, which it had while they were in the
// corner. In a wide window it also keeps clear of the scale bar.
TEST_CASE("The first-run card waits for the controls beside Details",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  const QQuickItem* const card = item_named(rig.harness, "firstRunCard");
  QQuickItem* const frame = item_named(rig.harness, "detailsFrame");
  REQUIRE(frame->setProperty("implicitHeight", short_card));
  select_a_station(rig);
  SECTION("under a short Details") {
    REQUIRE(scene_rect(*card).top() >= scene_rect(*frame).bottom());
    CHECK(card->isVisible());
    REQUIRE(frame->setProperty("implicitHeight", two_pane_card));
    REQUIRE(frame->setProperty("implicitHeight", short_card));
    REQUIRE(scene_rect(*card).top() >= scene_rect(*frame).bottom());
    CHECK_FALSE(card->isVisible());
  }
  SECTION("left of a tall one") {
    REQUIRE(frame->setProperty("implicitHeight", two_pane_card));
    // Clear of Details at 1264, but not of the scale bar at 1046.
    REQUIRE(rig.shell().setProperty("width", 1800));
    REQUIRE(scene_rect(*card).right() == 1180);
    CHECK_FALSE(card->isVisible());
    // Details at 1564, the scale bar at 1346.
    REQUIRE(rig.shell().setProperty("width", 2100));
    REQUIRE(scene_rect(*card).right() == 1330);
    CHECK(card->isVisible());
  }
  rig.state().selection()->clear();
  CHECK(card->isVisible());
}

namespace {

/// Details with a chart, and the expanded chart over it (docs/chart-design.md
/// §7.2).
class ExpandRig {
 public:
  ExpandRig()
      : shell_{dir_.path(), ShellWindow::usual, [this](const HttpRequest& r) {
                 return held_ ? mov::test::providers::hang(r)
                              : mov::test::providers::answer(r);
               }} {
    shell_.state().stationLayers()->install<Coops>(four_coops_layer());
    CHECK_FALSE(button().isEnabled());
    open_chart(shell_, "8729840");
  }

  [[nodiscard]] QuickHarness& harness() { return shell_.harness; }
  [[nodiscard]] mov::app::AppState& state() { return shell_.state(); }
  [[nodiscard]] const mov::app::Chart& chart() {
    return *state().details()->chart();
  }
  [[nodiscard]] QQuickItem& button() {
    return *item_named(harness(), "expandButton");
  }
  [[nodiscard]] QQuickItem& panel() {
    return *item_named(harness(), "detailsChart");
  }
  [[nodiscard]] const QObject& dialog() {
    return *popup_named(harness(), "expandedChart");
  }
  /// Tabs to `item` and presses Return.
  void open_from(const QQuickItem& item) {
    mov::test::tab_to(harness(), item);
    harness().press_key(Qt::Key_Return);
    REQUIRE(wait_until_opened(dialog()));
  }
  /// Requests wait from now on, until answer_held().
  void hold_answers() { held_ = true; }
  void answer_held() {
    // Details says that it loads before the request is out.
    REQUIRE(drive_until([&] { return shell_.transport->hanging() > 0; },
                        std::chrono::seconds{30}));
    held_ = false;
    REQUIRE(shell_.transport->complete_all(mov::test::providers::answer));
  }

 private:
  bool held_ = false;
  ScratchDir dir_;
  ShellRig shell_;
};

}  // namespace

TEST_CASE("Details' chart expands from its button and with Enter",
          "[ui][shell]") {
  ExpandRig rig;
  REQUIRE(rig.button().isEnabled());
  const bool by_enter = GENERATE(true, false);
  CAPTURE(by_enter);
  const QQuickItem& opener = by_enter ? rig.panel() : rig.button();
  rig.open_from(opener);
  CHECK(rig.chart().expanded()->active());
  CHECK_FALSE(rig.chart().panel()->active());
  rig.harness().press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(rig.dialog()));
  CHECK(opener.hasActiveFocus());
  CHECK(rig.chart().panel()->active());
}

TEST_CASE("The expanded chart is titled as the station's", "[ui][shell]") {
  ExpandRig rig;
  const QObject& dialog = rig.dialog();
  CHECK(dialog.property("title").toString() ==
        QStringLiteral("Pensacola · Water level"));
  CHECK(dialog.property("subtitle").toString() ==
        QStringLiteral("NOAA CO-OPS 8729840 · ") +
            rig.state().details()->unitLine());
  CHECK(dialog.property("glyph").toString() ==
        mov::test::icon_glyph(rig.harness(), "waves"));
  // As the panel's.
  CHECK(dialog.property("chartName").toString() ==
        QStringLiteral("Water level chart, Pensacola"));
}

TEST_CASE("Enter on the chart is the keyboard's, and with Ctrl a shortcut's",
          "[ui][shell]") {
  ExpandRig rig;
  // A press gives it the focus without the ring.
  rig.harness().click(rig.panel().mapToScene(QPointF{250.0, 60.0}));
  REQUIRE(rig.panel().hasActiveFocus());
  REQUIRE_FALSE(focus_ring_shown(rig.panel()));
  rig.harness().press_key(Qt::Key_Return, Qt::ControlModifier);
  CHECK_FALSE(rig.dialog().property("visible").toBool());
  rig.harness().press_key(Qt::Key_Enter, Qt::KeypadModifier);
  REQUIRE(wait_until_opened(rig.dialog()));
  CHECK(focus_ring_shown(*item_named(rig.harness(), "expandedChartView")));
  rig.harness().press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(rig.dialog()));
  CHECK(rig.panel().hasActiveFocus());
  CHECK(focus_ring_shown(rig.panel()));
}

TEST_CASE("Without a chart the expanded one closes, and the map has the focus",
          "[ui][shell]") {
  ExpandRig rig;
  const bool by_enter = GENERATE(true, false);
  const bool deselected = GENERATE(true, false);
  CAPTURE(by_enter, deselected);
  rig.open_from(by_enter ? rig.panel() : rig.button());
  if (deselected) {
    rig.state().selection()->clear();
  } else {
    rig.state().query()->chooseRange(0);
  }
  REQUIRE(wait_until_closed(rig.dialog()));
  CHECK(item_named(rig.harness(), "fallback")->hasActiveFocus());
}

// The plots get their height from the frame that first shows them: a hand on a
// slow machine finds none that a press would miss.
TEST_CASE("No frame shows a chart that does not take a press", "[ui][shell]") {
  ExpandRig rig;
  std::atomic<int> shown = 0;
  std::atomic<int> deaf = 0;
  // Goes before all that the frames look at.
  const QObject watch;
  // After the frame's polish, with this thread waiting where another renders.
  QObject::connect(
      &rig.harness().window(), &QQuickWindow::beforeSynchronizing, &watch,
      [&] {
        const auto* const chart = rig.harness().find("detailsChart");
        if (chart == nullptr or not chart->isVisible() or
            not chart->property("settled").toBool()) {
          return;
        }
        ++shown;
        deaf += mov::test::chart_takes_a_press(rig.harness()) ? 0 : 1;
      },
      Qt::DirectConnection);
  // A new chart each time.
  for (const int range : {0, 1, 0}) {
    const QPointer<QQuickItem> last{&rig.panel()};
    rig.state().query()->chooseRange(range);
    REQUIRE(drive_until(
        [&] {
          const auto* const chart = rig.harness().find("detailsChart");
          return last.isNull() and chart != nullptr and
                 chart->property("settled").toBool();
        },
        std::chrono::seconds{30}));
    const int before = shown;
    rig.harness().window().update();
    REQUIRE(
        drive_until([&] { return shown > before; }, std::chrono::seconds{30}));
  }
  CHECK(deaf == 0);
}

TEST_CASE("A fetch takes the focus to Cancel, and its landing to the chart",
          "[ui][shell]") {
  ExpandRig rig;
  const bool pressed = GENERATE(true, false);
  CAPTURE(pressed);
  if (pressed) {
    rig.harness().click(rig.panel().mapToScene(QPointF{250.0, 60.0}));
    REQUIRE(rig.panel().hasActiveFocus());
  } else {
    mov::test::tab_to(rig.harness(), rig.button());
  }
  rig.hold_answers();
  rig.state().query()->chooseRange(0);
  // The ring shows as it did before.
  const auto has_focus = [&](const char* name) {
    return drive_until(
        [&] {
          const QQuickItem* const item =
              rig.harness().find(QString::fromLatin1(name));
          return item != nullptr and item->hasActiveFocus() and
                 focus_ring_shown(*item) != pressed;
        },
        std::chrono::seconds{30});
  };
  CHECK(has_focus("detailsCancelButton"));
  rig.answer_held();
  CHECK(has_focus("detailsChart"));
}

// Beside the controls aside, a toast has the room left of them: clear of
// the card, and every part of it readable there.
TEST_CASE("A toast beside a tall Details card is clear of it", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path(), ShellWindow::narrowest};
  const QuickHarness& harness = rig.harness;
  QQuickItem* const frame = item_named(harness, "detailsFrame");
  select_a_station(rig);
  REQUIRE(frame->setProperty("implicitHeight", two_pane_card));
  IdleToasts source;
  rig.state().notifications()->post(toast_with_two_actions(source));
  const QQuickItem* const area = item_named(harness, "toastArea");
  REQUIRE(area->property("count").toInt() == 1);
  const QList<QQuickItem*> children = area->childItems();
  const auto toast = std::ranges::find_if(children, [](const QQuickItem* item) {
    return item->property("title").isValid();
  });
  REQUIRE(toast != children.end());
  const QQuickItem* const close = item_in(**toast, "closeButton");
  const double controls = layout_number(rig, "controlsLeft");
  CHECK(controls < scene_rect(*frame).left());
  const double bottom = rig.shell().property("height").toDouble() -
                        rig.shell().property("mapBottomInset").toDouble();
  REQUIRE(drive_until(
      [&] {
        const QRectF box = scene_rect(**toast);
        return box.width() > 0 and box.bottom() <= bottom;
      },
      std::chrono::seconds{5}));
  CHECK(scene_rect(**toast).left() >= 0);
  CHECK(scene_rect(**toast).right() < controls);
  CHECK(scene_rect(*close).right() < controls);
  const QQuickItem* const title =
      text_item(**toast, QStringLiteral("The station list is not new"));
  CHECK_FALSE(title->property("truncated").toBool());
  CHECK(scene_rect(*title).right() < controls);
}

// Decision 100: in the narrowest window the shell's cards stay inside it,
// and the widest toast stays clear of the map's corner (its controls'
// column, the scale bar and the attribution under them) with its Close
// button showing.
TEST_CASE("The shell in the narrowest window", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path(), ShellWindow::narrowest};
  open_drawer(rig);
  QuickHarness& harness = rig.harness;
  const double width = token(harness, "windowMinimumWidth").toDouble();
  const double height = token(harness, "windowMinimumHeight").toDouble();
  REQUIRE(rig.shell().property("width").toDouble() == width);
  const QRectF window{0.0, 0.0, width, height};
  select_a_station(rig);
  for (const char* const name :
       {"drawer", "sidePanel", "detailsFrame", "queryBar", "parameterField",
        "rangeField", "firstRunCard", "searchField"}) {
    INFO("item " << name);
    CHECK(window.contains(scene_rect(*item_named(harness, name))));
  }

  IdleToasts source;
  rig.state().notifications()->post(mov::app::Toast{
      .kind = mov::app::Toast::Kind::error,
      .message =
          {.title = QStringLiteral("The NOAA CO-OPS station list could not be "
                                   "refreshed from the server"),
           .body = QStringLiteral(
               "The server answered with a page that is not a station "
               "list. The list you have is kept, and the next start tries "
               "again."),
           .details = QStringLiteral("HTTP 502 Bad Gateway")},
      .origin = mov::app::ToastOrigin{
          .source = &source,
          .generation = mov::app::RequestGeneration{1},
          .actions = {{.label = QStringLiteral("Try again"),
                       .id = mov::app::ActionId{1}},
                      {.label = QStringLiteral("Open settings"),
                       .id = mov::app::ActionId{2}}}}});
  const QQuickItem* const area = item_named(harness, "toastArea");
  const QList<QQuickItem*> children = area->childItems();
  const auto toasts = std::ranges::find_if(
      children,
      [](const QQuickItem* item) { return item->property("title").isValid(); });
  REQUIRE(toasts != children.end());
  const double bottom_limit =
      height - rig.shell().property("mapBottomInset").toDouble();
  // The area lays its toast out at the next polish.
  CHECK(
      drive_until([&] { return scene_rect(**toasts).bottom() <= bottom_limit; },
                  std::chrono::seconds{5}));
  const QRectF toast = scene_rect(**toasts);
  // Clear of the controls and the scale bar beside them.
  const double corner = token(harness, "space4").toDouble() +
                        token(harness, "mapControlsWidth").toDouble() +
                        token(harness, "space3").toDouble() +
                        token(harness, "mapScaleWidth").toDouble();
  INFO("toast " << toast.left() << " to " << toast.right());
  CHECK(toast.right() <= width - corner);
  CHECK(toast.bottom() <= bottom_limit);
  const QRectF close = scene_rect(*item_in(*area, "closeButton"));
  CHECK(close.right() <= toast.right());
}

TEST_CASE("The theme button switches between light and dark", "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  QQuickItem* const button = item_named(harness, "themeButton");
  const mov::app::Appearance& appearance = *rig.state().appearance();
  REQUIRE_FALSE(appearance.dark());
  harness.click(*button);
  CHECK(appearance.dark());
  CHECK(appearance.theme() == mov::app::Appearance::Theme::Dark);
  CHECK(button->property("text").toString() ==
        QStringLiteral("Use light theme"));
  harness.click(*button);
  CHECK_FALSE(appearance.dark());
  CHECK(appearance.theme() == mov::app::Appearance::Theme::Light);
}

TEST_CASE("The Details star: an outline, filled for a favorite",
          "[ui][shell][search]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  rig.state().stationLayers()->install<Coops>(four_coops_layer());
  select_a_station(rig);
  QQuickItem* const star = item_named(harness, "favoriteButton");
  REQUIRE(
      drive_until([&] { return star->isVisible(); }, std::chrono::seconds{5}));
  const QQuickItem* const icon = icon_of(harness, *star, "star");
  CHECK_FALSE(icon->property("filled").toBool());
  CHECK(color_of(*icon) == token_color(harness, "textSecondary"));
  CHECK(color_of(*part(*star, "background")).alpha() == 0);

  harness.click(*star);
  CHECK(rig.state().favorites()->selectedIsFavorite());
  CHECK(icon->property("filled").toBool());
  CHECK(color_of(*icon) == token_color(harness, "warning"));
  // The filled glyph says it, not a tint.
  CHECK(color_of(*part(*star, "background")).alpha() == 0);

  // Removed elsewhere (search's Ctrl Enter): the star follows.
  rig.state().favorites()->toggleSelected();
  CHECK_FALSE(star->property("checked").toBool());
  CHECK_FALSE(icon->property("filled").toBool());
}

TEST_CASE("Search: type, move, choose, favorite and close from the keys",
          "[ui][shell][search]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  rig.state().stationLayers()->install<Coops>(four_coops_layer());
  QQuickItem* const field = item_named(harness, "searchField");
  QQuickItem* const panel = item_named(harness, "searchPanel");
  QQuickItem* const list = item_named(harness, "searchList");
  CHECK_FALSE(panel->isVisible());

  harness.press_key(Qt::Key_K, Qt::ControlModifier);
  REQUIRE(field->hasActiveFocus());
  CHECK(panel->isVisible());
  field->setProperty("text", QStringLiteral("872"));
  // Pensacola (8729840) and Panama City (8729108), by id with no map.
  CHECK(list->property("count").toInt() == 2);
  CHECK(list->property("currentIndex").toInt() == 0);
  harness.press_key(Qt::Key_Down);
  CHECK(list->property("currentIndex").toInt() == 1);
  harness.press_key(Qt::Key_Down);  // stays on the last row
  CHECK(list->property("currentIndex").toInt() == 1);
  harness.press_key(Qt::Key_Up);
  CHECK(list->property("currentIndex").toInt() == 0);

  SECTION("Ctrl Enter toggles the favorite and stays") {
    harness.press_key(Qt::Key_Return, Qt::ControlModifier);
    CHECK(rig.state().favorites()->contains(mov::view::CatalogRef<Coops>{
        .id = *mov::core::StationId<Coops>::make("8729108")}));
    CHECK(field->hasActiveFocus());
    // The favorite moves first, listed once; the keys' row is still it.
    CHECK(list->property("count").toInt() == 2);
    CHECK(list->property("currentIndex").toInt() == 0);
    CHECK(row_at(*list, 0)->property("stationId").toString() ==
          QStringLiteral("8729108"));
    CHECK(row_at(*list, 0)->property("section").toInt() ==
          static_cast<int>(mov::app::StationListModel::Section::Favorites));
  }

  SECTION("Enter selects, clears the field and gives the map the focus") {
    harness.press_key(Qt::Key_Down);
    harness.press_key(Qt::Key_Return);
    CHECK(mov::test::must(rig.state().selection()->current()) ==
          mov::view::StationRef{mov::view::CatalogRef<Coops>{
              .id = *mov::core::StationId<Coops>::make("8729840")}});
    CHECK(field->property("text").toString().isEmpty());
    CHECK(item_named(harness, "fallback")->hasActiveFocus());
    CHECK_FALSE(panel->isVisible());
    // The station is now a recent: the empty field lists it.
    harness.press_key(Qt::Key_K, Qt::ControlModifier);
    CHECK(list->property("count").toInt() == 1);
  }

  SECTION("Esc clears the text, then closes") {
    harness.press_key(Qt::Key_Escape);
    CHECK(field->property("text").toString().isEmpty());
    CHECK(field->hasActiveFocus());
    harness.press_key(Qt::Key_Escape);
    CHECK(item_named(harness, "fallback")->hasActiveFocus());
    CHECK_FALSE(panel->isVisible());
    CHECK_FALSE(rig.state().selection()->active());
  }

  SECTION("a click on a row's star toggles it, the row not chosen") {
    using Section = mov::app::StationListModel::Section;
    const auto id_at = [&](int index) {
      return row_at(*list, index)->property("stationId").toString();
    };
    const auto section_at = [&](int index) {
      return static_cast<Section>(
          row_at(*list, index)->property("section").toInt());
    };
    const auto star_at = [&](int index) {
      auto* const star =
          row_at(*list, index)
              ->findChild<QQuickItem*>(QStringLiteral("rowStar"));
      REQUIRE(star != nullptr);
      return star;
    };
    const auto filled = [&](int index) {
      return icon_of(harness, *star_at(index), "star")
          ->property("filled")
          .toBool();
    };
    REQUIRE(id_at(0) == QStringLiteral("8729108"));  // Panama City, current
    REQUIRE(id_at(1) == QStringLiteral("8729840"));  // Pensacola
    const mov::view::StationRef pensacola{mov::view::CatalogRef<Coops>{
        .id = *mov::core::StationId<Coops>::make("8729840")}};
    // A click on row `index`'s star once the panel is laid out round it
    // (the list's height follows its rows a frame later).
    const auto click_star = [&](int index) {
      REQUIRE(drive_until(
          [&] {
            return scene_rect(*panel).contains(
                scene_rect(*star_at(index)).center());
          },
          std::chrono::seconds{5}));
      harness.click(*star_at(index));
    };
    // One column of stars at the rows' right edge, each id left of its
    // star (G11 put each star left of an id of its own width).
    const QRectF star0 = scene_rect(*star_at(0));
    const QRectF star1 = scene_rect(*star_at(1));
    CHECK(star0.left() == star1.left());
    CHECK(star0.right() == star1.right());
    const auto* const id0 =
        row_at(*list, 0)->findChild<QQuickItem*>(QStringLiteral("rowId"));
    REQUIRE(id0 != nullptr);
    CHECK(scene_rect(*id0).right() <= star0.left());
    // Outlines: neither is a favorite.
    CHECK_FALSE(filled(0));
    CHECK_FALSE(filled(1));
    CHECK(color_of(*icon_of(harness, *star_at(1), "star")) ==
          token_color(harness, "textSecondary"));

    // Pensacola's star: it moves into Favorites, first, filled; the keys'
    // row stays on Panama City, now second.
    click_star(1);
    CHECK(rig.state().favorites()->contains(pensacola));
    CHECK(list->property("count").toInt() == 2);
    CHECK(id_at(0) == QStringLiteral("8729840"));
    CHECK(section_at(0) == Section::Favorites);
    CHECK(filled(0));
    CHECK(color_of(*icon_of(harness, *star_at(0), "star")) ==
          token_color(harness, "warning"));
    CHECK(star_at(0)->property("checked").toBool());
    CHECK(harness.accessibility_tree().contains(
        QStringLiteral("Button \"Favorite Pensacola\" checked")));
    CHECK(id_at(1) == QStringLiteral("8729108"));
    CHECK(section_at(1) == Section::Results);
    CHECK_FALSE(filled(1));
    CHECK(list->property("currentIndex").toInt() == 1);
    // Not chosen: nothing selected, the panel open, the field focused.
    CHECK_FALSE(rig.state().selection()->current().has_value());
    CHECK(field->hasActiveFocus());
    CHECK(panel->isVisible());
    CHECK(field->property("text").toString() == QStringLiteral("872"));

    // The star of the keys' row: Panama City moves into Favorites too, and
    // the keys follow it there.
    click_star(1);
    CHECK(list->property("count").toInt() == 2);
    CHECK(id_at(list->property("currentIndex").toInt()) ==
          QStringLiteral("8729108"));
    CHECK(section_at(list->property("currentIndex").toInt()) ==
          Section::Favorites);

    // Pensacola's again: removed, back among the results as an outline.
    const int at = id_at(0) == QStringLiteral("8729840") ? 0 : 1;
    click_star(at);
    CHECK_FALSE(rig.state().favorites()->contains(pensacola));
    CHECK(id_at(0) == QStringLiteral("8729108"));
    CHECK(section_at(0) == Section::Favorites);
    CHECK(id_at(1) == QStringLiteral("8729840"));
    CHECK(section_at(1) == Section::Results);
    CHECK_FALSE(filled(1));
    CHECK(list->property("currentIndex").toInt() == 0);
    CHECK(field->hasActiveFocus());
  }

  SECTION("a row made again under a still pointer keeps the keys' row") {
    REQUIRE(drive_until(
        [&] {
          return list->mapToScene({0, 0}).y() >
                 panel->mapToScene({0, 0}).y() + 20.0;
        },
        std::chrono::seconds{5}));
    // The pointer moves onto the second row: it is current. (The first
    // hover the panel sees is only where the pointer is: it may be a still
    // pointer the panel appeared under.)
    const QPointF second = scene_rect(*row_at(*list, 1)).center();
    harness.hover(second - QPointF{4.0, 0.0});
    CHECK(list->property("currentIndex").toInt() == 0);
    harness.hover(second);
    CHECK(list->property("currentIndex").toInt() == 1);
    // One result, then two again: the second row is made again under the
    // pointer, which has not moved. The top hit stays current.
    field->setProperty("text", QStringLiteral("8729840"));
    CHECK(list->property("count").toInt() == 1);
    field->setProperty("text", QStringLiteral("872"));
    CHECK(list->property("count").toInt() == 2);
    CHECK(list->property("currentIndex").toInt() == 0);
    CHECK_FALSE(drive_until([] { return false; },
                            std::chrono::milliseconds{300}));  // frames, hovers
    CHECK(list->property("currentIndex").toInt() == 0);
    harness.press_key(Qt::Key_Return);
    CHECK(mov::test::must(rig.state().selection()->current()) ==
          mov::view::StationRef{mov::view::CatalogRef<Coops>{
              .id = *mov::core::StationId<Coops>::make("8729108")}});
  }

  SECTION("a click chooses a row") {
    harness.press_key(Qt::Key_Down);  // the highlight does not matter
    QQuickItem* first = nullptr;
    REQUIRE(QMetaObject::invokeMethod(
        list, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, first), Q_ARG(int, 0)));
    REQUIRE(first != nullptr);
    CHECK(first->property("stationId").toString() == QStringLiteral("8729108"));
    // The panel is laid out (the list under its heading) at the next
    // polish, which the event loop runs.
    REQUIRE(drive_until(
        [&] {
          return list->mapToScene({0, 0}).y() >
                 panel->mapToScene({0, 0}).y() + 20.0;
        },
        std::chrono::seconds{5}));
    // Under the field, over the cards below it.
    CHECK(panel->mapToScene({0, 0}).y() >=
          field->mapToScene({0, field->height()}).y());
    harness.click(*first);
    REQUIRE(rig.state().selection()->active());
    CHECK(item_named(harness, "fallback")->hasActiveFocus());
  }
}
