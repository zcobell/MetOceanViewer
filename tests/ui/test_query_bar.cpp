// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Details bar in the harness (src/ui/qml/QueryBar.qml, RangePopover.qml
// and the units quick menu of DetailsPanel.qml; docs/gui-design.md §4.7,
// decisions 118 to 120): the frame, the bar pinned under its header and the
// panel, as the Shell holds them, over a real Query, SelectionFetch and
// Details whose fetches a FakeTransport answers. Per station: a CO-OPS
// station's Parameter, Datum and Range; a USGS site's Parameter waiting for
// its series; an NDBC buoy's; a project station's; and the bar kept when
// the fetch fails. Then the keys, the names screen readers hear, the Range
// popover and the units quick menu.

#include <QAccessible>
#include <QAccessibleInterface>
#include <QByteArray>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <initializer_list>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>

#include "../app/project_layer_fixtures.hpp"
#include "control_checklist.hpp"
#include "mov/app/details.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/menu_list_model.hpp"
#include "mov/app/model_comparison.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/selection_fetch.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/display.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"

namespace {

using mov::app::Details;
using mov::core::provider::Coops;
using mov::core::provider::Ndbc;
using mov::core::provider::Usgs;
using mov::test::item_named;
using mov::test::QuickHarness;
using mov::test::require_loaded;
using mov::test::providers::FakeResponse;
using mov::test::providers::FakeTransport;
using mov::test::providers::Hang;
using mov::test::providers::HttpRequest;
using namespace std::chrono_literals;

const mov::core::Time now =
    mov::test::providers::at(std::chrono::year{2026} / 10 / 1, 3h);

/// Pensacola as a gauge of many products: ten rows, so its Parameter menu
/// has a filter field, and four datums.
constexpr std::string_view pensacola_gauge =
    R"({"id":"8729840","name":"Pensacola","lon":-87.2112,"lat":30.4044,
 "coops":{"observed":["six_minute","hourly"],
          "met":["wind","air_pressure","air_temperature","water_temperature"],
          "predictions":"any_interval",
          "datums_offered":["MHHW","MSL","MLLW","NAVD88"],
          "datums":{"MHHW":0.195,"MLLW":-0.188,"NAVD88":-0.09}}})";

std::shared_ptr<const mov::io::CoopsCatalog> coops_catalog() {
  auto read = mov::io::parse_station_catalog(
      mov::test::catalog_text("noaa_coops", pensacola_gauge),
      mov::core::Time{std::chrono::sys_days{std::chrono::year{2030} / 1 / 1}},
      {});
  REQUIRE(read.has_value());
  auto* catalog = std::get_if<mov::io::CoopsCatalog>(&read->value);
  REQUIRE(catalog != nullptr);
  return std::make_shared<const mov::io::CoopsCatalog>(std::move(*catalog));
}

/// The settings: UTC, metric.
mov::view::UserSettings in_utc() {
  mov::view::UserSettings settings;
  settings.preferences.display.zone =
      mov::view::DisplayZone{*mov::view::ZoneId::make("UTC")};
  return settings;
}

/// The bar, the panel and their providers over a FakeTransport answering
/// with `script`, the CO-OPS list installed.
struct Rig {
  explicit Rig(FakeTransport::Script script)
      : time{now},
        fake{mov::test::providers::fake_network(
            std::move(script),
            mov::providers::NetworkOptions{.clock_start = now})} {
    auto layer = mov::app::build_layer<Coops>(coops_catalog());
    REQUIRE(layer.has_value());
    layers.install<Coops>(*std::move(layer));
  }

  void select(const mov::view::StationRef& station) {
    selection.select(station);
    time.advance(0ms);
  }
  void select_pensacola() {
    select(mov::view::CatalogRef<Coops>{
        .id = mov::test::providers::station<Coops>("8729840")});
  }
  void select_river() {
    select(mov::view::CatalogRef<Usgs>{
        .id = mov::test::providers::station<Usgs>("USGS-01646500")});
  }
  void select_buoy() {
    select(mov::view::CatalogRef<Ndbc>{
        .id = mov::test::providers::station<Ndbc>("41002")});
  }
  [[nodiscard]] bool settle() {
    return mov::test::drive_until(
        [this] { return details.kind() != Details::Kind::Loading; }, 30s);
  }

  mov::test::ManualTime time;
  mov::test::FakeZones zones{{"UTC", "America/Chicago"}, "UTC"};
  mov::test::providers::FakeNetwork fake;
  mov::test::providers::DataProviderSet providers{*fake.network};
  mov::app::SettingsStore settings{in_utc()};
  mov::app::Selection selection;
  mov::app::StationLayers layers;
  mov::app::ProjectLayerListModel projects;
  mov::app::DisplaySetting display{settings, zones, time};
  mov::app::SavedAnswers saved;
  mov::app::RunPairs pairs{projects, layers};
  mov::app::Query query{selection,
                        {.layers = layers, .pairs = pairs, .saved = saved},
                        time,
                        display};
  mov::app::SelectionFetch fetch{
      {.selection = selection, .query = query, .saved = saved},
      providers.refs(),
      time,
      time};
  mov::app::ModelComparison comparison{
      {.pairs = pairs, .layers = projects, .query = query, .saved = saved},
      providers.refs(),
      time,
      time};
  Details details{{.selection = selection,
                   .query = query,
                   .display = display,
                   .comparison = comparison},
                  fetch,
                  {.catalogs = layers, .projects = projects},
                  time,
                  time,
                  time};
};

/// The frame, the bar and the panel, as the Shell places them; the
/// Settings page the panel asks for, recorded.
const QByteArray frame_bar_and_panel = R"(
import QtQuick
import QtQuick.Layouts
import MetOceanViewer
DetailsFrame {
    id: frame
    required property Query query
    required property DisplaySetting display
    property string settingsAsked: ""
    width: 520
    height: 900
    pinned: QueryBar {
        objectName: "queryBar"
        Layout.fillWidth: true
        query: frame.query
        display: frame.display
        shownName: frame.details.seriesTitle
    }
    DetailsPanel {
        objectName: "detailsPanel"
        Layout.fillWidth: true
        details: frame.details
        display: frame.display
        chartName: "Water level chart"
        onSettingsRequested: section => frame.settingsAsked = section
    }
}
)";

void load(QuickHarness& harness, Rig& rig) {
  static_cast<void>(require_loaded(harness.load_source(
      frame_bar_and_panel,
      {{QStringLiteral("selection"),
        QVariant::fromValue(static_cast<QObject*>(&rig.selection))},
       {QStringLiteral("details"),
        QVariant::fromValue(static_cast<QObject*>(&rig.details))},
       {QStringLiteral("query"),
        QVariant::fromValue(static_cast<QObject*>(&rig.query))},
       {QStringLiteral("display"),
        QVariant::fromValue(static_cast<QObject*>(&rig.display))}})));
  REQUIRE(harness.show());
}

QQuickItem* field(const QuickHarness& harness, const char* name) {
  return item_named(harness, name);
}

QString text_of(const QuickHarness& harness, const char* name) {
  return field(harness, name)->property("text").toString();
}

QString name_of(QQuickItem& item) {
  QAccessibleInterface* const node =
      QAccessible::queryAccessibleInterface(&item);
  REQUIRE(node != nullptr);
  return node->text(QAccessible::Name);
}

QString reason_of(const QuickHarness& harness, const char* name) {
  return field(harness, name)->property("unavailableReason").toString();
}

/// The popup of the MenuField `name`.
QObject* menu_popup(const QuickHarness& harness, const char* name) {
  auto* const popup =
      field(harness, name)
          ->findChild<QObject*>(QStringLiteral("menuFieldPopup"));
  REQUIRE(popup != nullptr);
  return popup;
}

QQuickItem* menu_list(const QuickHarness& harness, const char* name) {
  auto* const list =
      field(harness, name)
          ->findChild<QQuickItem*>(QStringLiteral("menuFieldList"));
  REQUIRE(list != nullptr);
  return list;
}

/// The Range field's popover, and what it holds.
QObject* range_popover(const QuickHarness& harness) {
  auto* const popover =
      field(harness, "rangeField")
          ->findChild<QObject*>(QStringLiteral("rangePopover"));
  REQUIRE(popover != nullptr);
  return popover;
}
QQuickItem* popover_content(const QuickHarness& harness) {
  auto* const content = qobject_cast<QQuickItem*>(
      range_popover(harness)->property("contentItem").value<QObject*>());
  REQUIRE(content != nullptr);
  return content;
}

/// Chooses the CO-OPS parameter `label`, as its menu's row does, and runs
/// the edit's fetch.
void choose_parameter(Rig& rig, const char* label) {
  const mov::app::MenuListModel& menu = *rig.query.productMenu();
  for (int i = 0; i < menu.rowCount({}); ++i) {
    const auto role = [&](int r) { return menu.data(menu.index(i), r); };
    if (role(mov::app::MenuListModel::LabelRole).toString() ==
        QString::fromUtf8(label)) {
      rig.query.chooseProduct(role(mov::app::MenuListModel::RowRole).toInt());
      rig.time.advance(0ms);
      REQUIRE(rig.settle());
      return;
    }
  }
  FAIL("no parameter " << label);
}

/// Types `text` in the date field `item` in place of what it holds.
void retype(QuickHarness& harness, QQuickItem& item, const QString& text) {
  harness.click(item);
  harness.press_key(Qt::Key_A, Qt::ControlModifier);
  type_text(harness, text);
}

}  // namespace

TEST_CASE("The Details bar at a CO-OPS station: Parameter, Datum, Range",
          "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  REQUIRE(rig.settle());

  CHECK(field(harness, "queryBar")->isVisible());
  CHECK(text_of(harness, "parameterField") == QStringLiteral("Water level"));
  CHECK(text_of(harness, "datumField") == QStringLiteral("MSL"));
  CHECK(text_of(harness, "rangeField") == QStringLiteral("Last 3 days"));
  // Screen readers hear each field's label and value, the value's meaning
  // as its description.
  CHECK(name_of(*field(harness, "parameterField")) ==
        QStringLiteral("Parameter: Water level"));
  CHECK(name_of(*field(harness, "datumField")) == QStringLiteral("Datum: MSL"));
  CHECK(name_of(*field(harness, "rangeField")) ==
        QStringLiteral("Range: Last 3 days, up to now"));
  CHECK(mov::test::accessible_description(*field(harness, "datumField")) ==
        QStringLiteral("Mean sea level"));

  SECTION("Tab: the header's buttons, then Parameter, Datum and Range") {
    QQuickItem* const close = item_named(harness, "detailsCloseButton");
    for (int tabs = 0; tabs < 10 and not close->hasActiveFocus(); ++tabs) {
      mov::test::tab(harness);
    }
    REQUIRE(close->hasActiveFocus());
    mov::test::tab(harness);
    CHECK(field(harness, "parameterField")->hasActiveFocus());
    mov::test::tab(harness);
    CHECK(field(harness, "datumField")->hasActiveFocus());
    mov::test::tab(harness);
    CHECK(field(harness, "rangeField")->hasActiveFocus());
    CHECK(mov::test::focus_ring_shown(*field(harness, "rangeField")));
  }

  SECTION("Parameter: typing filters, the arrows move, Enter chooses") {
    QObject* const popup = menu_popup(harness, "parameterField");
    mov::test::open_from_keyboard(harness, *field(harness, "parameterField"),
                                  *popup);
    // Grouped: water level, meteorological, oceanographic.
    const QString tree = harness.accessibility_tree();
    INFO(tree.toStdString());
    CHECK(tree.contains(QStringLiteral("Heading \"Water level\"")));
    CHECK(tree.contains(QStringLiteral("Heading \"Meteorological\"")));
    type_text(harness, QStringLiteral("wind"));
    CHECK(menu_list(harness, "parameterField")->property("count").toInt() == 1);
    harness.press_key(Qt::Key_Return);
    REQUIRE(mov::test::wait_until_closed(*popup));
    CHECK(text_of(harness, "parameterField") == QStringLiteral("Wind"));
    // Wind takes no datum: the Datum field is off and says why, its tab
    // stop kept.
    CHECK(reason_of(harness, "datumField") ==
          QStringLiteral("Wind takes no datum"));
    CHECK(mov::test::accessible_description(*field(harness, "datumField")) ==
          QStringLiteral("Wind takes no datum"));
    mov::test::tab(harness);
    CHECK(field(harness, "datumField")->hasActiveFocus());
    harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    CHECK_FALSE(
        menu_popup(harness, "datumField")->property("visible").toBool());
  }

  SECTION("Parameter: Escape closes it, nothing chosen") {
    QObject* const popup = menu_popup(harness, "parameterField");
    mov::test::open_from_keyboard(harness, *field(harness, "parameterField"),
                                  *popup);
    harness.press_key(Qt::Key_Down);
    harness.press_key(Qt::Key_Escape);
    REQUIRE(mov::test::wait_until_closed(*popup));
    CHECK(text_of(harness, "parameterField") == QStringLiteral("Water level"));
    CHECK(field(harness, "parameterField")->hasActiveFocus());
  }

  SECTION("Datum: the arrows and Enter choose another") {
    QObject* const popup = menu_popup(harness, "datumField");
    mov::test::open_from_keyboard(harness, *field(harness, "datumField"),
                                  *popup);
    // Five datums: no filter field, the list takes the keys.
    harness.press_key(Qt::Key_Down);  // MLLW
    harness.press_key(Qt::Key_Down);  // NAVD88
    harness.press_key(Qt::Key_Return);
    REQUIRE(mov::test::wait_until_closed(*popup));
    CHECK(text_of(harness, "datumField") == QStringLiteral("NAVD88"));
    CHECK(rig.query.datumMenu()->chosenLabel() == QStringLiteral("NAVD88"));
  }
}

TEST_CASE("The Details bar at a USGS site: Parameter waits for the series",
          "[ui][details][query-bar]") {
  SECTION("while the series list loads") {
    Rig rig{[](const HttpRequest&) { return FakeResponse{.when = Hang{}}; }};
    QuickHarness harness;
    load(harness, rig);
    rig.select_river();
    CHECK(field(harness, "parameterField")->property("busy").toBool());
    CHECK(text_of(harness, "parameterField") == QStringLiteral("Loading…"));
    CHECK(reason_of(harness, "parameterField") ==
          QStringLiteral("Loading the site's series…"));
    CHECK(
        mov::test::accessible_description(*field(harness, "parameterField")) ==
        QStringLiteral("Loading the site's series…"));
    CHECK_FALSE(field(harness, "datumField")->isVisible());
    CHECK(field(harness, "rangeField")->isVisible());
    CHECK(reason_of(harness, "rangeField").isEmpty());
    // A click opens nothing yet.
    harness.click(*field(harness, "parameterField"));
    CHECK_FALSE(
        menu_popup(harness, "parameterField")->property("visible").toBool());
  }
  SECTION("once it has arrived") {
    Rig rig{mov::test::providers::answer};
    QuickHarness harness;
    load(harness, rig);
    rig.select_river();
    REQUIRE(mov::test::drive_until(
        [&rig] { return not rig.query.seriesPending(); }, 30s));
    QQuickItem* const parameter = field(harness, "parameterField");
    CHECK_FALSE(parameter->property("busy").toBool());
    CHECK(reason_of(harness, "parameterField").isEmpty());
    CHECK_FALSE(text_of(harness, "parameterField").isEmpty());
    CHECK(text_of(harness, "parameterField") ==
          rig.query.productMenu()->chosenLabel());
    // Each row's detail starts with its parameter code.
    CHECK(rig.query.productMenu()->chosenDetail().startsWith(
        QStringLiteral("000")));
  }
}

TEST_CASE("The Details bar at an NDBC buoy: no datum, groups of columns",
          "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  rig.select_buoy();
  REQUIRE(rig.settle());
  CHECK_FALSE(field(harness, "datumField")->isVisible());
  // No column chosen: the buoy's first.
  CHECK(text_of(harness, "parameterField") == QStringLiteral("Automatic"));
  QObject* const popup = menu_popup(harness, "parameterField");
  mov::test::open_from_keyboard(harness, *field(harness, "parameterField"),
                                *popup);
  // The groups' headings, named as written (drawn in capitals); the list
  // makes the rows it shows, so a filter brings the later groups in.
  const auto check_headings = [&harness](
                                  std::initializer_list<const char*> groups) {
    const QString tree = harness.accessibility_tree();
    INFO(tree.toStdString());
    for (const char* const group : groups) {
      CHECK(tree.contains(
          QStringLiteral("Heading \"%1\"").arg(QString::fromLatin1(group))));
    }
  };
  check_headings({"Wind", "Waves"});
  type_text(harness, QStringLiteral("temp"));
  check_headings({"Air", "Water"});
  for (int i = 0; i < 4; ++i) {
    harness.press_key(Qt::Key_Backspace);
  }
  type_text(harness, QStringLiteral("wave height"));
  harness.press_key(Qt::Key_Return);
  REQUIRE(mov::test::wait_until_closed(*popup));
  CHECK(text_of(harness, "parameterField") == QStringLiteral("Wave height"));
}

TEST_CASE("The Details bar at a project station: its file's series, no range",
          "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  rig.select(mov::view::ProjectStationRef{.layer = mov::view::LayerId{1},
                                          .station = 0});
  CHECK(field(harness, "queryBar")->isVisible());
  CHECK(reason_of(harness, "parameterField") ==
        QStringLiteral("Every series of the file"));
  CHECK_FALSE(field(harness, "datumField")->isVisible());
  CHECK(reason_of(harness, "rangeField") ==
        QStringLiteral("A file's series cover their own times"));
  // Off, they keep their tab stops.
  QQuickItem* const range = field(harness, "rangeField");
  for (int tabs = 0; tabs < 10 and not range->hasActiveFocus(); ++tabs) {
    mov::test::tab(harness);
  }
  CHECK(range->hasActiveFocus());
}

TEST_CASE("A run's wind is named by its speed, in the zone of its times",
          "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::hang};
  rig.settings.update([](mov::view::UserSettings& s) {
    s.preferences.display.zone =
        mov::view::DisplayZone{*mov::view::ZoneId::make("America/Chicago")};
  });
  rig.time.advance(100 * 24h);
  REQUIRE(rig.display.zoneAbbreviation() == QStringLiteral("CST"));
  QuickHarness harness;
  load(harness, rig);
  CHECK(text_of(harness, "parameterField") == QStringLiteral("None"));
  // Of September 1.
  const mov::view::LayerId run = mov::test::app::add_table(
      rig.projects, mov::test::app::wind_table(), QStringLiteral("fort.72"));
  rig.select(mov::view::ProjectStationRef{.layer = run, .station = 0});
  REQUIRE(rig.settle());
  rig.time.advance(0ms);

  CHECK(text_of(harness, "parameterField") == QStringLiteral("Wind speed"));
  CHECK(text_of(harness, "zoneLabel") == QStringLiteral("CDT"));
  CHECK(
      field(harness, "unitsButton")->property("zoneAbbreviation").toString() ==
      QStringLiteral("CDT"));
  // Four chips leave it no room beside them.
  const QQuickItem* const title = field(harness, "detailsSeriesTitle");
  CHECK(title->property("text").toString() == QStringLiteral("Wind speed"));
  REQUIRE(mov::test::drive_until(
      [title] { return not title->property("truncated").toBool(); }, 5s));
  // Their wrap comes with a later layout than the title's width.
  const QQuickItem* const chips = field(harness, "seriesChips");
  CHECK(mov::test::drive_until(
      [title, chips] { return chips->y() >= title->height(); }, 5s));
}

TEST_CASE("A failed fetch keeps the Details bar", "[ui][details][query-bar]") {
  Rig rig{[](const HttpRequest&) {
    return mov::test::providers::json(
        mov::test::providers::bytes_of(
            "io/coops/error_datum_not_at_station.json"),
        400);
  }};
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Failed);
  CHECK(field(harness, "queryBar")->isVisible());
  CHECK(text_of(harness, "datumField") == QStringLiteral("MSL"));
  CHECK(reason_of(harness, "datumField").isEmpty());
  // Another datum is a new request: the way out of a failure.
  const auto sent = rig.fake.log->requests.size();
  QObject* const popup = menu_popup(harness, "datumField");
  harness.click(*field(harness, "datumField"));
  REQUIRE(mov::test::wait_until_opened(*popup));
  harness.press_key(Qt::Key_Down);  // MLLW
  harness.press_key(Qt::Key_Return);
  REQUIRE(mov::test::wait_until_closed(*popup));
  CHECK(text_of(harness, "datumField") == QStringLiteral("MLLW"));
  rig.time.advance(0ms);  // the edit's fetch starts in the next turn
  REQUIRE(rig.settle());
  CHECK(rig.fake.log->requests.size() > sent);
  CHECK(rig.fake.log->urls().back().contains(QStringLiteral("datum=MLLW")));
  CHECK(field(harness, "queryBar")->isVisible());
}

TEST_CASE("The Range popover: presets, a Custom range, the calendar",
          "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  REQUIRE(rig.settle());
  QQuickItem* const range = field(harness, "rangeField");
  auto* const popover =
      range->findChild<QObject*>(QStringLiteral("rangePopover"));
  REQUIRE(popover != nullptr);
  mov::test::open_from_keyboard(harness, *range, *popover);
  mov::test::check_drawn_in_window(harness, *popover);
  const QString tree = harness.accessibility_tree();
  INFO(tree.toStdString());
  // The presets, the current one checked and focused.
  CHECK(tree.contains(
      QStringLiteral("RadioButton \"Last 3 days\" focused checked")));
  CHECK(tree.contains(QStringLiteral("RadioButton \"Last 30 days\"")));
  CHECK(tree.contains(QStringLiteral("EditableText \"From\"")));
  CHECK(tree.contains(QStringLiteral("EditableText \"To\"")));
  CHECK(tree.contains(QStringLiteral("Button \"Fetch range\"")));
  QQuickItem* const content = qobject_cast<QQuickItem*>(
      popover->property("contentItem").value<QObject*>());
  REQUIRE(content != nullptr);
  CHECK(mov::test::item_in(*content, "rangeZoneNote")->property("text") ==
        QStringLiteral("Times in UTC"));

  SECTION("a preset applies on Enter and closes it") {
    harness.press_key(Qt::Key_Down);
    harness.press_key(Qt::Key_Return);
    REQUIRE(mov::test::wait_until_closed(*popover));
    CHECK(rig.query.rangeIndex() == 2);
    CHECK(text_of(harness, "rangeField") == QStringLiteral("Last 5 days"));
    CHECK(range->hasActiveFocus());
  }

  SECTION("a Custom range is fetched only on Fetch range") {
    auto* const from = mov::test::item_in(*content, "rangeFrom");
    auto* const to = mov::test::item_in(*content, "rangeTo");
    CHECK(from->property("text").toString() ==
          QStringLiteral("Sep 28, 2026 03:00"));
    CHECK(to->property("text").toString() ==
          QStringLiteral("Oct 1, 2026 03:00"));
    // A day picked on the calendar goes to From, keeping its time, then
    // the calendar edits To.
    QQuickItem* const calendar = mov::test::item_in(*content, "rangeCalendar");
    harness.click(
        *calendar->findChild<QQuickItem*>(QStringLiteral("calendarPrevious")));
    harness.click(*mov::test::item_in(*calendar, "day27"));
    CHECK(from->property("text").toString() ==
          QStringLiteral("Sep 27, 2026 03:00"));
    CHECK(to->property("selected").toBool());
    CHECK(rig.query.rangeIndex() == 1);  // nothing applied yet
    // A wrong time says so, and nothing is fetched.
    const auto sent = rig.fake.log->requests.size();
    retype(harness, *to, QStringLiteral("tomorrow"));
    CHECK(to->property("invalid").toBool());
    CHECK(mov::test::accessible_description(*to) ==
          QStringLiteral("Not a date and time"));
    CHECK(mov::test::item_in(*content, "rangeToProblem")->isVisible());
    harness.click(*mov::test::item_in(*content, "rangeFetch"));
    CHECK(popover->property("visible").toBool());
    CHECK(rig.query.rangeIndex() == 1);
    // Before From: said once asked.
    retype(harness, *to, QStringLiteral("2026-09-20 12:00"));
    CHECK_FALSE(to->property("invalid").toBool());
    harness.click(*mov::test::item_in(*content, "rangeFetch"));
    CHECK(mov::test::item_in(*content, "rangeProblem")->property("text") ==
          QStringLiteral("From must come before To."));
    rig.time.advance(0ms);  // a fetch would start in the next turn
    CHECK(rig.fake.log->requests.size() == sent);
    // Fixed, it is.
    retype(harness, *to, QStringLiteral("2026-09-29 12:00"));
    harness.click(*mov::test::item_in(*content, "rangeFetch"));
    REQUIRE(mov::test::wait_until_closed(*popover));
    CHECK(rig.query.rangeIndex() == 4);
    CHECK(text_of(harness, "rangeField") == QStringLiteral("Sep 27 – 29"));
    rig.time.advance(0ms);
    REQUIRE(rig.settle());
    CHECK(rig.fake.log->requests.size() > sent);
  }

  SECTION("one day picked for both is the whole day") {
    QQuickItem* const calendar = mov::test::item_in(*content, "rangeCalendar");
    harness.click(
        *calendar->findChild<QQuickItem*>(QStringLiteral("calendarPrevious")));
    harness.click(*mov::test::item_in(*calendar, "day27"));
    harness.click(*mov::test::item_in(*calendar, "day27"));
    CHECK(mov::test::item_in(*content, "rangeFrom")->property("text") ==
          QStringLiteral("Sep 27, 2026 00:00"));
    CHECK(mov::test::item_in(*content, "rangeTo")->property("text") ==
          QStringLiteral("Sep 27, 2026 23:59"));
  }

  SECTION("Escape closes it, nothing applied") {
    harness.press_key(Qt::Key_Escape);
    REQUIRE(mov::test::wait_until_closed(*popover));
    CHECK(rig.query.rangeIndex() == 1);
  }
}

TEST_CASE("Hourly water levels not published yet: the panel says why",
          "[ui][details][query-bar]") {
  // As CO-OPS answers for recent weeks: hourly_height has no data yet.
  Rig rig{[](const HttpRequest& r) {
    return r.url.toString().contains(QStringLiteral("product=hourly_height"))
               ? mov::test::providers::json(mov::test::providers::bytes_of(
                     "io/coops/error_no_data.json"))
               : mov::test::providers::answer(r);
  }};
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  REQUIRE(rig.settle());
  const QString why = QStringLiteral(
      "NOAA publishes hourly water levels only once they are verified, some "
      "weeks later.");
  const QQuickItem* const note = item_named(harness, "detailsObservedNote");
  CHECK_FALSE(note->isVisible());

  // Beside predictions: a note under them.
  choose_parameter(rig, "Water level, hourly");
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK(note->isVisible());
  CHECK(note->property("text").toString() == why);
  // A range after now has no observations to publish.
  const qint64 end = rig.query.rangeEndMs().toLongLong();
  constexpr qint64 day = 86'400'000;
  REQUIRE(rig.query.setCustomRange(end + day, end + 2 * day) ==
          mov::app::Query::RangeOutcome::Accepted);
  rig.time.advance(0ms);
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  CHECK_FALSE(note->isVisible());
  rig.query.chooseRange(0);
  // Alone: the empty state's sentence.
  choose_parameter(rig, "Observed only, hourly");
  CHECK(rig.details.kind() == Details::Kind::Failed);
  CHECK(rig.details.messageTitle() == why);
  CHECK_FALSE(note->isVisible());
}

TEST_CASE("Days after today are for a parameter with predictions",
          "[ui][details][query-bar]") {
  // Decision 121.
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  REQUIRE(rig.settle());
  QQuickItem* const range = field(harness, "rangeField");
  QObject* const popover = range_popover(harness);
  const auto open = [&] {
    harness.click(*range);
    REQUIRE(mov::test::wait_until_opened(*popover));
  };
  const auto tomorrow_is_off = [&] {
    QQuickItem* const calendar =
        mov::test::item_in(*popover_content(harness), "rangeCalendar");
    return mov::test::accessible_description(
        *mov::test::item_in(*calendar, "day2"));
  };
  open();
  CHECK(tomorrow_is_off().isEmpty());  // "Water level"
  harness.press_key(Qt::Key_Escape);
  REQUIRE(mov::test::wait_until_closed(*popover));

  choose_parameter(rig, "Observed only, 6 min");
  open();
  CHECK(tomorrow_is_off() == QStringLiteral("After today"));
  QQuickItem* const to =
      mov::test::item_in(*popover_content(harness), "rangeTo");
  retype(harness, *to, QStringLiteral("2026-10-09 12:00"));
  CHECK(to->property("invalid").toBool());
  CHECK(mov::test::item_in(*popover_content(harness), "rangeToProblem")
            ->property("text") == QStringLiteral("After today"));
  harness.press_key(Qt::Key_Return);
  CHECK(popover->property("visible").toBool());
  CHECK(rig.query.rangeIndex() == 1);
  harness.press_key(Qt::Key_Escape);
  REQUIRE(mov::test::wait_until_closed(*popover));

  choose_parameter(rig, "Predicted only, 6 min");
  open();
  CHECK(tomorrow_is_off().isEmpty());
  retype(harness, *to, QStringLiteral("2026-10-09 12:00"));
  CHECK_FALSE(to->property("invalid").toBool());
  harness.press_key(Qt::Key_Return);
  REQUIRE(mov::test::wait_until_closed(*popover));
  CHECK(text_of(harness, "rangeField") == QStringLiteral("Sep 28 – Oct 9"));
  const QQuickItem* const note = item_named(harness, "rangeLimitNote");
  CHECK_FALSE(note->isVisible());

  // The range kept by a parameter without predictions: the bar says why.
  choose_parameter(rig, "Observed only, 6 min");
  CHECK(note->isVisible());
  CHECK(note->property("text") == QStringLiteral("No data after today"));
}

TEST_CASE("The Range calendar of an NDBC buoy starts in 1970",
          "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  rig.select_buoy();
  QQuickItem* const range = field(harness, "rangeField");
  auto* const popover =
      range->findChild<QObject*>(QStringLiteral("rangePopover"));
  REQUIRE(popover != nullptr);
  harness.click(*range);
  REQUIRE(mov::test::wait_until_opened(*popover));
  QQuickItem* const content = qobject_cast<QQuickItem*>(
      popover->property("contentItem").value<QObject*>());
  QQuickItem* const calendar = mov::test::item_in(*content, "rangeCalendar");
  CHECK(calendar->property("earliestDay").toInt() == 0);
  // A day of December 1969, off: the reason is on screen.
  REQUIRE(QMetaObject::invokeMethod(calendar, "highlight", Q_ARG(int, -1)));
  harness.click(*mov::test::item_in(*calendar, "day12"));
  QQuickItem* const reason = mov::test::item_in(*calendar, "calendarReason");
  CHECK(reason->property("text").toString() ==
        QStringLiteral("NDBC data begin in 1970"));
  CHECK(mov::test::item_in(*content, "rangeFrom")->property("text") ==
        QStringLiteral("Sep 28, 2026 03:00"));  // nothing picked
  // Typed, the same limit and the same reason.
  QQuickItem* const from = mov::test::item_in(*content, "rangeFrom");
  retype(harness, *from, QStringLiteral("1969-12-31"));
  CHECK(from->property("invalid").toBool());
  CHECK(mov::test::item_in(*content, "rangeFromProblem")->property("text") ==
        QStringLiteral("NDBC data begin in 1970"));
}

TEST_CASE("A range carried to a buoy from before its data says why",
          "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  constexpr qint64 day = 86'400'000;
  REQUIRE(rig.query.setCustomRange(-90 * day, 10 * day) ==
          mov::app::Query::RangeOutcome::Accepted);
  QQuickItem* const note = item_named(harness, "rangeLimitNote");
  CHECK_FALSE(note->isVisible());
  rig.select_buoy();
  CHECK(note->isVisible());
  CHECK(note->property("text") == QStringLiteral("NDBC data begin in 1970"));
}

TEST_CASE("What a station no longer offers is said until the next choice",
          "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  const QQuickItem* const note = item_named(harness, "goneNote");
  CHECK_FALSE(note->isVisible());
  // A session's choice, from when there was an air gap sensor.
  rig.query.start_with(mov::view::from_saved(mov::view::SavedCoops{
      .station = mov::test::providers::station<Coops>("8729840"),
      .wish = mov::view::CoopsWish{.product = mov::core::coops::AirGap{},
                                   .datum = mov::core::coops::Datum::msl,
                                   .datum_by = mov::view::DatumBy::user}}));
  rig.select_pensacola();
  CHECK(note->isVisible());
  CHECK(note->property("text") ==
        QStringLiteral("This station no longer offers Air gap"));
  choose_parameter(rig, "Predicted only, 6 min");
  CHECK_FALSE(note->isVisible());
}

TEST_CASE("A date field left alone keeps its instant",
          "[ui][details][query-bar]") {
  // 01:30 on November 1, 2026 comes twice in Chicago: at 06:30Z and, once
  // the clocks are set back, at 07:30Z. The text is the same for both.
  Rig rig{mov::test::providers::answer};
  rig.time.advance(24h * 60);  // to November 30
  rig.settings.update([](mov::view::UserSettings& s) {
    s.preferences.display.zone = *mov::view::ZoneId::make("America/Chicago");
  });
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  const auto ms = [](int day, std::chrono::minutes time) {
    return static_cast<qint64>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            (std::chrono::sys_days{std::chrono::year{2026} / 11 / day} + time)
                .time_since_epoch())
            .count());
  };
  const qint64 second = ms(1, 7h + 30min);
  REQUIRE(rig.query.setCustomRange(second, ms(3, 0min)) ==
          mov::app::Query::RangeOutcome::Accepted);
  QObject* const popover = range_popover(harness);
  harness.click(*field(harness, "rangeField"));
  REQUIRE(mov::test::wait_until_opened(*popover));
  QQuickItem* const content = popover_content(harness);
  QQuickItem* const from = mov::test::item_in(*content, "rangeFrom");
  CHECK(from->property("text") == QStringLiteral("Nov 1, 2026 01:30"));

  SECTION("the other field edited") {
    retype(harness, *mov::test::item_in(*content, "rangeTo"),
           QStringLiteral("2026-11-04 12:00"));
  }
  SECTION("the zone changed there and back") {
    for (const char* const id : {"UTC", "America/Chicago"}) {
      rig.settings.update([id](mov::view::UserSettings& s) {
        s.preferences.display.zone = *mov::view::ZoneId::make(id);
      });
    }
    CHECK(from->property("text") == QStringLiteral("Nov 1, 2026 01:30"));
  }
  harness.click(*mov::test::item_in(*content, "rangeFetch"));
  REQUIRE(mov::test::wait_until_closed(*popover));
  CHECK(rig.query.rangeStartMs() == second);
}

TEST_CASE("A typed time the clocks skip is no time",
          "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::answer};
  rig.settings.update([](mov::view::UserSettings& s) {
    s.preferences.display.zone = *mov::view::ZoneId::make("America/Chicago");
  });
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  harness.click(*field(harness, "rangeField"));
  REQUIRE(mov::test::wait_until_opened(*range_popover(harness)));
  QQuickItem* const content = popover_content(harness);
  QQuickItem* const from = mov::test::item_in(*content, "rangeFrom");
  retype(harness, *from, QStringLiteral("2026-03-08 02:30"));
  CHECK(mov::test::item_in(*content, "rangeFromProblem")->property("text") ==
        QStringLiteral("The clocks skip that time"));
  // Another zone has that time: what was typed is read again in it.
  rig.settings.update([](mov::view::UserSettings& s) {
    s.preferences.display.zone = *mov::view::ZoneId::make("UTC");
  });
  CHECK_FALSE(from->property("invalid").toBool());
}

TEST_CASE("The Range calendar's today is the day it is opened",
          "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  REQUIRE(rig.settle());
  choose_parameter(rig, "Observed only, 6 min");  // it stops at today
  QQuickItem* const range = field(harness, "rangeField");
  QObject* const popover = range_popover(harness);
  harness.click(*range);
  REQUIRE(mov::test::wait_until_opened(*popover));
  QQuickItem* const calendar =
      mov::test::item_in(*popover_content(harness), "rangeCalendar");
  const auto off = [calendar](const char* day) {
    return not mov::test::accessible_description(
                   *mov::test::item_in(*calendar, day))
                   .isEmpty();
  };
  CHECK_FALSE(off("day1"));
  CHECK(off("day2"));
  harness.press_key(Qt::Key_Escape);
  REQUIRE(mov::test::wait_until_closed(*popover));

  SECTION("opened again after midnight") {
    rig.time.advance(24h);
    harness.click(*range);
    REQUIRE(mov::test::wait_until_opened(*popover));
    CHECK_FALSE(off("day2"));
    CHECK(off("day3"));
  }
  SECTION("a zone where it is still yesterday, chosen while open") {
    harness.click(*range);
    REQUIRE(mov::test::wait_until_opened(*popover));
    rig.settings.update([](mov::view::UserSettings& s) {
      s.preferences.display.zone = *mov::view::ZoneId::make("America/Chicago");
    });
    // 03:00 UTC on October 1 is September 30, 22:00: the calendar shows
    // September, and October 1 is off.
    CHECK_FALSE(off("day30"));
    harness.click(
        *calendar->findChild<QQuickItem*>(QStringLiteral("calendarNext")));
    CHECK(off("day1"));
    // The fields show the same instants in the new zone.
    QQuickItem* const content = popover_content(harness);
    CHECK(mov::test::item_in(*content, "rangeFrom")->property("text") ==
          QStringLiteral("Sep 27, 2026 22:00"));
    CHECK(mov::test::item_in(*content, "rangeTo")->property("text") ==
          QStringLiteral("Sep 30, 2026 22:00"));
  }
}

TEST_CASE("The Range calendar edits the field last clicked",
          "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  REQUIRE(rig.settle());
  QObject* const popover = range_popover(harness);
  harness.click(*field(harness, "rangeField"));
  REQUIRE(mov::test::wait_until_opened(*popover));
  QQuickItem* const content = popover_content(harness);
  auto* const from = mov::test::item_in(*content, "rangeFrom");
  auto* const to = mov::test::item_in(*content, "rangeTo");
  QQuickItem* const calendar = mov::test::item_in(*content, "rangeCalendar");
  harness.click(
      *calendar->findChild<QQuickItem*>(QStringLiteral("calendarPrevious")));
  harness.click(*from);
  harness.click(*mov::test::item_in(*calendar, "day27"));
  REQUIRE(to->property("selected").toBool());
  // From again, to correct it: it kept the focus, and is still the one.
  harness.click(*from);
  CHECK(from->property("selected").toBool());
  harness.click(*mov::test::item_in(*calendar, "day26"));
  CHECK(from->property("text").toString() ==
        QStringLiteral("Sep 26, 2026 03:00"));
  CHECK(to->property("text").toString() == QStringLiteral("Oct 1, 2026 03:00"));
}

TEST_CASE("Another station closes the Details bar's popups",
          "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  REQUIRE(rig.settle());
  SECTION("the Parameter menu") {
    QObject* const popup = menu_popup(harness, "parameterField");
    mov::test::open_from_keyboard(harness, *field(harness, "parameterField"),
                                  *popup);
    type_text(harness, QStringLiteral("wind"));
    rig.select_buoy();
    CHECK(mov::test::wait_until_closed(*popup));
  }
  SECTION("the Range popover") {
    QObject* const popover = range_popover(harness);
    mov::test::open_from_keyboard(harness, *field(harness, "rangeField"),
                                  *popover);
    rig.select_buoy();
    CHECK(mov::test::wait_until_closed(*popover));
  }
}

TEST_CASE("A USGS site's series arriving keep the Range popover open",
          "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  rig.select_river();
  REQUIRE(rig.query.seriesPending());
  QObject* const popover = range_popover(harness);
  harness.click(*field(harness, "rangeField"));
  REQUIRE(mov::test::wait_until_opened(*popover));
  REQUIRE(mov::test::drive_until(
      [&rig] { return not rig.query.seriesPending(); }, 30s));
  CHECK(popover->property("visible").toBool());
}

TEST_CASE("Fetch range fetches the same range again after a failure",
          "[ui][details][query-bar]") {
  Rig rig{[](const HttpRequest&) {
    return mov::test::providers::json(
        mov::test::providers::bytes_of(
            "io/coops/error_datum_not_at_station.json"),
        400);
  }};
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  REQUIRE(rig.settle());
  QObject* const popover = range_popover(harness);
  const auto fetch_range = [&] {
    harness.click(*field(harness, "rangeField"));
    REQUIRE(mov::test::wait_until_opened(*popover));
    harness.click(*mov::test::item_in(*popover_content(harness), "rangeFetch"));
    REQUIRE(mov::test::wait_until_closed(*popover));
    rig.time.advance(0ms);  // a fetch starts in the next turn
    REQUIRE(rig.settle());
  };
  fetch_range();  // the preset's range, fixed
  REQUIRE(rig.query.rangeIndex() == 4);
  REQUIRE(rig.details.kind() == Details::Kind::Failed);
  const auto sent = rig.fake.log->requests.size();
  fetch_range();
  CHECK(rig.fake.log->requests.size() > sent);
}

TEST_CASE("A second click closes the Range popover and the units menu",
          "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  mov::test::check_clicks_toggle(harness, *field(harness, "rangeField"),
                                 *range_popover(harness));
  mov::test::check_popup_gap(harness, *field(harness, "rangeField"),
                             *range_popover(harness));
  harness.click(*field(harness, "rangeField"));
  REQUIRE(mov::test::wait_until_closed(*range_popover(harness)));
  const QQuickItem* const units = item_named(harness, "unitsButton");
  const auto* const menu =
      units->findChild<QObject*>(QStringLiteral("unitsMenu"));
  REQUIRE(menu != nullptr);
  mov::test::check_clicks_toggle(harness, *units, *menu);
  mov::test::check_popup_gap(harness, *units, *menu);
}

TEST_CASE("The units quick menu edits the one setting",
          "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  REQUIRE(rig.settle());
  REQUIRE(rig.details.kind() == Details::Kind::Ready);
  QQuickItem* const button = item_named(harness, "unitsButton");
  CHECK(name_of(*button) == QStringLiteral("Units and time zone"));
  CHECK(mov::test::accessible_description(*button) ==
        QStringLiteral("m above MSL, UTC"));
  auto* const menu = button->findChild<QObject*>(QStringLiteral("unitsMenu"));
  REQUIRE(menu != nullptr);
  mov::test::open_from_keyboard(harness, *button, *menu);
  const QString tree = harness.accessibility_tree();
  INFO(tree.toStdString());
  CHECK(tree.contains(QStringLiteral("\"Metric\" checked")));
  CHECK(tree.contains(QStringLiteral("\"English\"\n")));
  CHECK(tree.contains(QStringLiteral("\"System (UTC)\"\n")));
  CHECK(tree.contains(QStringLiteral("\"UTC\" checked")));
  CHECK(tree.contains(QStringLiteral("\"All time zones…\"")));
  const auto row = [menu](const char* name) {
    auto* const found = menu->findChild<QQuickItem*>(QString::fromLatin1(name));
    REQUIRE(found != nullptr);
    return found;
  };

  SECTION("English: the setting, shown at once, nothing fetched") {
    const auto sent = rig.fake.log->requests.size();
    harness.click(*row("unitsEnglish"));
    REQUIRE(mov::test::wait_until_closed(*menu));
    CHECK(rig.settings.current().preferences.display.units ==
          mov::core::UnitSystem::english);
    REQUIRE(mov::test::drive_until(
        [&rig] {
          return rig.details.unitLine() == QStringLiteral("ft above MSL");
        },
        10s));
    rig.time.advance(0ms);  // a fetch would start in the next turn
    CHECK(rig.fake.log->requests.size() == sent);
  }

  SECTION("a zone: the setting, and the menu closes") {
    harness.press_key(Qt::Key_Escape);
    REQUIRE(mov::test::wait_until_closed(*menu));
    rig.settings.update([](mov::view::UserSettings& s) {
      s.preferences.display.zone = *mov::view::ZoneId::make("America/Chicago");
    });
    mov::test::open_from_keyboard(harness, *button, *menu);
    const auto zone_row = [menu](const QString& text) {
      for (QQuickItem* const item : menu->findChildren<QQuickItem*>()) {
        if (item->property("text").toString() == text and
            item->property("checkable").toBool()) {
          return item;
        }
      }
      return static_cast<QQuickItem*>(nullptr);
    };
    QQuickItem* const utc = zone_row(QStringLiteral("UTC"));
    REQUIRE(utc != nullptr);
    harness.click(*utc);
    CHECK(mov::test::wait_until_closed(*menu));
    CHECK(rig.settings.current().preferences.display.zone ==
          mov::view::DisplayZone{*mov::view::ZoneId::make("UTC")});
    // The zone just left stays in the menu, to go back to.
    mov::test::open_from_keyboard(harness, *button, *menu);
    CHECK(harness.accessibility_tree().contains(
        QStringLiteral("\"America/Chicago\"")));
  }

  SECTION("All time zones… asks for Settings at Units & time") {
    harness.click(*row("unitsAllZones"));
    REQUIRE(mov::test::wait_until_closed(*menu));
    CHECK(harness.root().property("settingsAsked").toString() ==
          QStringLiteral("units"));
  }
}

TEST_CASE("The Details bar fits the panel", "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  const QQuickItem* const bar = field(harness, "queryBar");
  const QRectF frame =
      item_named(harness, "detailsPanel")->mapRectToScene(QRectF{0, 0, 1, 1});
  const QRectF row =
      bar->mapRectToScene(QRectF{0, 0, bar->width(), bar->height()});
  for (const char* const name :
       {"parameterField", "datumField", "rangeField"}) {
    INFO(name);
    QQuickItem* const item = field(harness, name);
    const QRectF rect =
        item->mapRectToScene(QRectF{0, 0, item->width(), item->height()});
    CHECK(rect.left() >= row.left());
    CHECK(rect.right() <= row.right() + 0.5);
    const bool fills = std::string_view{name} == "parameterField";
    CHECK((fills or item->width() >= item->implicitWidth() - 0.5));
    mov::test::check_target_size(*item);
  }
  CHECK(row.left() == frame.left());
}

namespace {

/// The visible text items in `root` that show `text`.
QList<const QQuickItem*> shown_texts(const QQuickItem& root,
                                     const QString& text) {
  QList<const QQuickItem*> found;
  for (const QQuickItem* const item : root.findChildren<QQuickItem*>()) {
    if (item->isVisible() and item->property("text").toString() == text and
        item->property("truncated").isValid()) {
      found.append(item);
    }
  }
  return found;
}

}  // namespace

TEST_CASE("At the card's width the Details bar and units line elide nothing",
          "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  rig.select_pensacola();
  REQUIRE(rig.settle());
  const auto check_whole = [&harness] {
    for (const char* const name :
         {"parameterField", "datumField", "rangeField"}) {
      const QQuickItem* const item = field(harness, name);
      const QString text = item->property("text").toString();
      INFO(name << ": " << text.toStdString() << ", " << item->width()
                << " px of " << item->implicitWidth());
      const QList<const QQuickItem*> labels = shown_texts(*item, text);
      REQUIRE(labels.size() == 1);
      CHECK_FALSE(labels.front()->property("truncated").toBool());
    }
  };
  // The default CO-OPS parameter, the datum, the range, whole.
  check_whole();
  const auto choose = [&rig, &harness](const char* from, const char* to) {
    const auto ms = [&rig](const char* text) {
      return rig.query.parseInstant(QString::fromLatin1(text)).toLongLong();
    };
    REQUIRE(rig.query.setCustomRange(ms(from), ms(to)) ==
            mov::app::Query::RangeOutcome::Accepted);
    rig.time.advance(0ms);
    REQUIRE(rig.settle());
    // The layout follows at the next polish.
    CHECK(mov::test::drive_until(
        [&] {
          const QQuickItem* const range = field(harness, "rangeField");
          return range->width() == std::min(range->implicitWidth(), qreal{212});
        },
        5s));
  };
  // A Custom range's days, of this year; the accessible name in full.
  choose("2026-08-19 21:12", "2026-08-25 21:12");
  REQUIRE(text_of(harness, "rangeField") == QStringLiteral("Aug 19 – 25"));
  check_whole();
  CHECK(name_of(*field(harness, "rangeField")) ==
        QStringLiteral("Range: Custom range, Aug 19, 2026 21:12 to "
                       "Aug 25, 2026 21:12 UTC"));
  // Across a month, and of another year within one month.
  choose("2026-07-28 21:12", "2026-08-25 21:12");
  REQUIRE(text_of(harness, "rangeField") == QStringLiteral("Jul 28 – Aug 25"));
  check_whole();
  choose("2004-09-12", "2004-09-19");
  REQUIRE(text_of(harness, "rangeField") ==
          QStringLiteral("Sep 12 – 18, 2004"));
  check_whole();
  // With a year it does not fit (214 px; over two years, 251): it elides at
  // the field's most, its tooltip and accessible name whole.
  choose("2025-12-19 21:12", "2026-01-25 21:12");
  REQUIRE(text_of(harness, "rangeField") ==
          QStringLiteral("Dec 19, 2025 – Jan 25, 2026"));
  QQuickItem* const range = field(harness, "rangeField");
  CHECK(range->width() == 212);
  CHECK(name_of(*range) ==
        QStringLiteral("Range: Custom range, Dec 19, 2025 21:12 to "
                       "Jan 25, 2026 21:12 UTC"));
  CHECK(range->mapRectToScene(range->boundingRect()).right() <=
        field(harness, "queryBar")
                ->mapRectToScene(field(harness, "queryBar")->boundingRect())
                .right() +
            0.5);
  CHECK(text_of(harness, "parameterField") == QStringLiteral("Water level"));
  // The units line: the unit and datum whole, the zone as "UTC".
  const QQuickItem* const units = field(harness, "unitsButton");
  for (const QString& text :
       {QStringLiteral("m above MSL"), QStringLiteral("· UTC")}) {
    INFO(text.toStdString());
    const QList<const QQuickItem*> labels = shown_texts(*units, text);
    REQUIRE(labels.size() == 1);
    CHECK_FALSE(labels.front()->property("truncated").toBool());
  }
}
