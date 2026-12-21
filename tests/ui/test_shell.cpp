// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The shell over the map (src/ui/qml/Shell.qml; docs/gui-design.md §6.6),
// on the composition's AppState in a scratch directory, without the map:
// Tab order across the shell, the rail and its panel, the Data tab's rows
// bound to StationLayers, the Details frame, the first-run card (its
// dismissal remembered in the settings file), and the layout in the
// narrowest window. The commands: test_shell_commands.cpp.

#include <QByteArray>
#include <QColor>
#include <QGuiApplication>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "control_checklist.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/first_run.hpp"
#include "mov/app/message.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/side_panel_state.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/station_search.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/must.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/network_rows.hpp"
#include "mov/view/station_ref.hpp"
#include "shell_rig.hpp"

using namespace mov::test;
using mov::core::StationType;
using mov::core::provider::Coops;

namespace {

/// The four CO-OPS stations of mov/test/catalogs.hpp as an installed layer.
mov::app::SharedLayer<Coops> four_coops_layer() {
  auto read = mov::io::parse_station_catalog(
      catalog_text("noaa_coops", four_coops_stations),
      mov::core::Time{std::chrono::sys_days{std::chrono::year{2030} / 1 / 1}},
      {});
  REQUIRE(read.has_value());
  auto* const catalog = std::get_if<mov::io::Catalog<Coops>>(&read->value);
  REQUIRE(catalog != nullptr);
  auto built = mov::app::build_layer<Coops>(
      std::make_shared<const mov::io::Catalog<Coops>>(std::move(*catalog)));
  REQUIRE(built.has_value());
  return *std::move(built);
}

/// The Data tab's row `index` (StationTypeListModel's order).
QQuickItem* network_row(const QuickHarness& harness, int index) {
  return item_named(harness, ("networkRow" + std::to_string(index)).c_str());
}

/// The index of `source`'s provider row, or with `type` of that type's
/// row, in view::network_rows (StationTypeListModel's order).
int row_of(mov::core::DataSource source,
           std::optional<StationType> type = std::nullopt) {
  const auto found = std::ranges::find_if(
      mov::view::network_rows, [source, type](const mov::view::NetworkRow& r) {
        return r.source() == source and r.type == type;
      });
  REQUIRE(found != mov::view::network_rows.end());
  return static_cast<int>(found - mov::view::network_rows.begin());
}

/// The index of `type`'s row.
int row_of(StationType type) {
  return row_of(mov::core::source_of(type), type);
}

/// The switch of a type row, or the eye of a provider row.
QQuickItem* row_control(const QQuickItem& row, const char* name) {
  auto* const control = row.findChild<QQuickItem*>(QString::fromLatin1(name));
  INFO("control " << name);
  REQUIRE(control != nullptr);
  return control;
}

/// Selects the CO-OPS station 8729840 (Pensacola), which shows Details.
void select_a_station(ShellRig& rig) {
  const auto id = mov::core::StationId<Coops>::make("8729840");
  REQUIRE(id.has_value());
  rig.state().selection()->select(mov::view::CatalogRef<Coops>{.id = *id});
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
    QStringLiteral("Show NOAA CO-OPS stations"),
    QStringLiteral("Water level"),
    QStringLiteral("Meteorological"),
    QStringLiteral("Air gap"),
    QStringLiteral("Tide predictions"),
    QStringLiteral("Show USGS stations"),
    QStringLiteral("Stream gauges"),
    QStringLiteral("Show NDBC stations"),
    QStringLiteral("Buoys"),
    QStringLiteral("Fixed stations"),
    // Add data is disabled until G13: skipped. The first-run card.
    QStringLiteral("Update settings"),
    QStringLiteral("Dismiss"),
};

/// A source of toasts with actions, which acts on none.
class IdleSource final : public mov::app::ToastSource {
 public:
  void act(mov::app::ActionId /*id*/,
           mov::app::RequestGeneration /*generation*/) override {}
};

/// The delegate of row `index` of `list` (a ListView).
QQuickItem* row_at(QQuickItem& list, int index) {
  QQuickItem* row = nullptr;
  REQUIRE(QMetaObject::invokeMethod(
      &list, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, row), Q_ARG(int, index)));
  REQUIRE(row != nullptr);
  return row;
}

/// The geometry of `item` in the window's coordinates.
QRectF window_rect(const QQuickItem& item) {
  return item.mapRectToScene(QRectF{0.0, 0.0, item.width(), item.height()});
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
               window_rect(*drawer).contains(window_rect(*panel));
      },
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
    const QStringList names = tab_through(rig.harness, count + 1);
    // Its header: the favorite star, then Close (Download and Expand are
    // disabled until Phase 5).
    const auto details_at = order.indexOf(QStringLiteral("Fixed stations")) + 1;
    CHECK(names.at(details_at) == QStringLiteral("Favorite"));
    CHECK(names.at(details_at + 1) == QStringLiteral("Close details"));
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
          "    PageTab \"Query\"\n"
          "  Pane \"Data\"\n"
          "    Button \"Hide panel\"\n"
          "    Heading \"Observation networks\"\n"
          "    Button \"Show NOAA CO-OPS stations\"\n"
          "    Switch \"Water level\" checked\n"
          "    Switch \"Meteorological\" checked\n"
          "    Switch \"Air gap\" checked\n"
          "    Switch \"Tide predictions\"\n"
          "    Button \"Show USGS stations\" checked\n"
          "    Switch \"Stream gauges\" checked\n"
          "    Button \"Show NDBC stations\" checked\n"
          "    Switch \"Buoys\" checked\n"
          "    Switch \"Fixed stations\" checked\n"
          "    Heading \"Projects\"\n"
          "    StaticText \"Bring your own data\"\n"
          "    StaticText \"Station netCDF and IMEDS files. Drop them here or "
          "anywhere on the map.\"\n"
          "    Button \"Add data…\" disabled\n"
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

// Decision 104: the panel is a drawer on the rail's current tab.
TEST_CASE("The drawer opens on a tab, swaps pages and closes",
          "[ui][shell][drawer]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  QuickHarness& harness = rig.harness;
  const mov::app::SidePanelState& state = *rig.state().sidePanel();
  QObject* const rail = item_named(harness, "rail");
  QQuickItem* const data = container_item(*rail, 0);
  QQuickItem* const query = container_item(*rail, 1);
  const QQuickItem* const drawer = item_named(harness, "drawer");
  const QQuickItem* const panel = item_named(harness, "sidePanel");
  const QQuickItem* const data_page = item_named(harness, "dataPanel");
  const QQuickItem* const query_page = item_named(harness, "queryPanel");
  // Closed at first: the map has the space.
  REQUIRE_FALSE(panel->isVisible());
  const double closed_width = drawer->width();

  SECTION("never on hover") {
    harness.hover(*query);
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
    const QRectF surface = window_rect(*drawer);
    CHECK(surface.contains(window_rect(*panel)));
    CHECK(surface.contains(window_rect(*data)));
    // The join runs from under the current tab to the panel, at its height.
    const QRectF join = window_rect(*item_named(harness, "drawerJoin"));
    const QRectF tab = window_rect(*data);
    CHECK(join.top() == tab.top());
    CHECK(join.bottom() == tab.bottom());
    CHECK(join.left() == tab.left());
    CHECK(join.right() >= window_rect(*panel).left());
    // One tint: the joined tab draws none of its own, which would darken
    // where the two translucent tints overlap.
    const auto* const tint =
        data->findChild<QQuickItem*>(QStringLiteral("railTabBackground"));
    REQUIRE(tint != nullptr);
    CHECK(tint->property("color").value<QColor>().alpha() == 0);
  }

  SECTION("another tab swaps the page; the join follows it") {
    harness.click(*data);
    harness.click(*query);
    CHECK(panel->isVisible());
    CHECK(panel->property("title").toString() == QStringLiteral("Query"));
    CHECK(query_page->isVisible());
    CHECK_FALSE(data_page->isVisible());
    CHECK(window_rect(*item_named(harness, "drawerJoin")).top() ==
          window_rect(*query).top());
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

TEST_CASE("The Data tab's rows show StationLayers and switch its types",
          "[ui][shell]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};
  open_drawer(rig);
  QuickHarness& harness = rig.harness;
  mov::app::StationLayers& layers = *rig.state().stationLayers();
  using mov::core::DataSource;
  const int coops = row_of(DataSource::noaa_coops);
  const int coops_water_level = row_of(StationType::coops_water_level);
  const int coops_predictions = row_of(StationType::coops_predictions);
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
  CHECK(count_text(row_of(StationType::coops_met)) ==
        QStringLiteral("1 in view"));
  CHECK(count_text(row_of(StationType::coops_air_gap)) ==
        QStringLiteral("0 in view"));
  // Off by default (decision 70), counted all the same.
  CHECK(count_text(coops_predictions) == QStringLiteral("1 in view"));
  // Drawn: the shown types' stations, each once.
  CHECK(count_text(coops) == QStringLiteral("2 in view"));
  // The others have no layer yet.
  CHECK(count_text(row_of(DataSource::usgs)).isEmpty());
  CHECK(count_text(row_of(DataSource::ndbc)).isEmpty());

  QQuickItem* const coops_eye =
      row_control(*network_row(harness, coops), "eye");
  QQuickItem* const predictions =
      row_control(*network_row(harness, coops_predictions), "typeSwitch");
  // Some CO-OPS types are shown, not all.
  CHECK_FALSE(coops_eye->property("checked").toBool());
  CHECK(coops_eye->property("glyph") ==
        QVariant{icon_glyph(harness, "visibility")});
  CHECK(accessible_description(*coops_eye) ==
        QStringLiteral("2 in view, some types shown"));
  CHECK(accessible_description(*predictions) == QStringLiteral("1 in view"));

  SECTION("a type's switch shows its type") {
    harness.click(*predictions);
    CHECK(layers.shown().contains(StationType::coops_predictions));
    CHECK(predictions->property("checked").toBool());
    // All CO-OPS types now: the eye is on, and Panama City is drawn.
    CHECK(coops_eye->property("checked").toBool());
    CHECK(count_text(coops) == QStringLiteral("3 in view"));
    harness.click(*predictions);
    CHECK_FALSE(layers.shown().contains(StationType::coops_predictions));
    CHECK_FALSE(predictions->property("checked").toBool());
  }

  SECTION("a provider's eye shows all its types, then none") {
    harness.click(*coops_eye);
    CHECK((layers.shown() & mov::view::types_of(DataSource::noaa_coops)) ==
          mov::view::types_of(DataSource::noaa_coops));
    CHECK(coops_eye->property("checked").toBool());
    harness.click(*coops_eye);
    CHECK(
        (layers.shown() & mov::view::types_of(DataSource::noaa_coops)).empty());
    CHECK_FALSE(coops_eye->property("checked").toBool());
    CHECK(coops_eye->property("glyph") ==
          QVariant{icon_glyph(harness, "visibility_off")});
    CHECK_FALSE(
        row_control(*network_row(harness, coops_water_level), "typeSwitch")
            ->property("checked")
            .toBool());
    CHECK(count_text(coops) == QStringLiteral("0 in view"));
  }

  SECTION("a change made elsewhere reaches the rows") {
    layers.set_shown(mov::core::TypeSet{});
    CHECK_FALSE(
        row_control(*network_row(harness, coops_water_level), "typeSwitch")
            ->property("checked")
            .toBool());
    CHECK_FALSE(coops_eye->property("checked").toBool());
  }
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
  CHECK(window_rect(*card).left() >= window_rect(*panel).right());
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
       {"drawer", "sidePanel", "detailsFrame", "firstRunCard", "searchField"}) {
    INFO("item " << name);
    CHECK(window.contains(window_rect(*item_named(harness, name))));
  }

  IdleSource source;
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
  CHECK(drive_until(
      [&] { return window_rect(**toasts).bottom() <= bottom_limit; },
      std::chrono::seconds{5}));
  const QRectF toast = window_rect(**toasts);
  // Clear of the controls and the scale bar beside them.
  const double corner = token(harness, "space4").toDouble() +
                        token(harness, "mapControlsWidth").toDouble() +
                        token(harness, "space3").toDouble() +
                        token(harness, "mapScaleWidth").toDouble();
  INFO("toast " << toast.left() << " to " << toast.right());
  CHECK(toast.right() <= width - corner);
  CHECK(toast.bottom() <= bottom_limit);
  const QRectF close = window_rect(*item_in(*area, "closeButton"));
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
            return window_rect(*panel).contains(
                window_rect(*star_at(index)).center());
          },
          std::chrono::seconds{5}));
      harness.click(*star_at(index));
    };
    // One column of stars at the rows' right edge, each id left of its
    // star (G11 put each star left of an id of its own width).
    const QRectF star0 = window_rect(*star_at(0));
    const QRectF star1 = window_rect(*star_at(1));
    CHECK(star0.left() == star1.left());
    CHECK(star0.right() == star1.right());
    const auto* const id0 =
        row_at(*list, 0)->findChild<QQuickItem*>(QStringLiteral("rowId"));
    REQUIRE(id0 != nullptr);
    CHECK(window_rect(*id0).right() <= star0.left());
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
    const QPointF second = window_rect(*row_at(*list, 1)).center();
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
