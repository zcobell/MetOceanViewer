// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Details bar in the harness (src/ui/qml/QueryBar.qml, RangePopover.qml
// and the units quick menu of DetailsPanel.qml; docs/gui-design.md §4.7,
// decisions 113 to 115): the frame, the bar pinned under its header and the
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
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <initializer_list>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>

#include "control_checklist.hpp"
#include "mov/app/details.hpp"
#include "mov/app/menu_list_model.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/query.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/selection_fetch.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/network.hpp"
#include "mov/test/catalogs.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/view/display.hpp"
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
  mov::providers::CoopsProvider coops{*fake.network};
  mov::providers::UsgsProvider usgs{*fake.network};
  mov::providers::NdbcProvider ndbc{*fake.network};
  mov::app::SettingsStore settings{in_utc()};
  mov::app::Selection selection;
  mov::app::StationLayers layers;
  mov::app::ProjectLayerListModel projects;
  mov::app::Query query{selection, layers, time, zones, settings};
  mov::app::SelectionFetch fetch{selection, query,
                                 mov::app::FetchProviders{coops, usgs, ndbc},
                                 time, time};
  Details details{selection, query,
                  fetch,     {.catalogs = layers, .projects = projects},
                  time,      time};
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
    property string settingsAsked: ""
    width: 520
    height: 900
    pinned: QueryBar {
        objectName: "queryBar"
        Layout.fillWidth: true
        query: frame.query
    }
    DetailsPanel {
        objectName: "detailsPanel"
        Layout.fillWidth: true
        details: frame.details
        query: frame.query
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
        QVariant::fromValue(static_cast<QObject*>(&rig.query))}})));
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

void type(QuickHarness& harness, const QString& characters) {
  for (const QChar character : characters) {
    harness.press_key(static_cast<Qt::Key>(character.toUpper().unicode()),
                      Qt::NoModifier, QString{character});
  }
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
  CHECK(text_of(harness, "datumField") == QStringLiteral("MLLW"));
  CHECK(text_of(harness, "rangeField") == QStringLiteral("Last 24 hours"));
  // Screen readers hear each field's label and value, the value's meaning
  // as its description.
  CHECK(name_of(*field(harness, "parameterField")) ==
        QStringLiteral("Parameter: Water level"));
  CHECK(name_of(*field(harness, "datumField")) ==
        QStringLiteral("Datum: MLLW"));
  CHECK(name_of(*field(harness, "rangeField")) ==
        QStringLiteral("Range: Last 24 hours"));
  CHECK(mov::test::accessible_description(*field(harness, "datumField")) ==
        QStringLiteral("Mean lower low water"));
  CHECK(mov::test::accessible_description(*field(harness, "rangeField")) ==
        QStringLiteral("Last 24 hours, Sep 30, 03:00 to Oct 1, 03:00 UTC"));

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
    type(harness, QStringLiteral("wind"));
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
  type(harness, QStringLiteral("temp"));
  check_headings({"Air", "Water"});
  for (int i = 0; i < 4; ++i) {
    harness.press_key(Qt::Key_Backspace);
  }
  type(harness, QStringLiteral("wave height"));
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
  CHECK(text_of(harness, "datumField") == QStringLiteral("MLLW"));
  CHECK(reason_of(harness, "datumField").isEmpty());
  // Another datum is a new request: the way out of a failure.
  const auto sent = rig.fake.log->requests.size();
  QObject* const popup = menu_popup(harness, "datumField");
  harness.click(*field(harness, "datumField"));
  REQUIRE(mov::test::wait_until_opened(*popup));
  harness.press_key(Qt::Key_Up);  // MSL
  harness.press_key(Qt::Key_Return);
  REQUIRE(mov::test::wait_until_closed(*popup));
  CHECK(text_of(harness, "datumField") == QStringLiteral("MSL"));
  rig.time.advance(0ms);  // the edit's fetch starts in the next turn
  REQUIRE(rig.settle());
  CHECK(rig.fake.log->requests.size() > sent);
  CHECK(rig.fake.log->urls().back().contains(QStringLiteral("datum=MSL")));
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
  QObject* const popover =
      range->findChild<QObject*>(QStringLiteral("rangePopover"));
  REQUIRE(popover != nullptr);
  mov::test::open_from_keyboard(harness, *range, *popover);
  mov::test::check_drawn_in_window(harness, *popover);
  const QString tree = harness.accessibility_tree();
  INFO(tree.toStdString());
  // The presets, the current one checked and focused.
  CHECK(tree.contains(
      QStringLiteral("RadioButton \"Last 24 hours\" focused checked")));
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
          QStringLiteral("Sep 30, 2026 03:00"));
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
    CHECK(rig.query.rangeIndex() == 0);  // nothing applied yet
    // A wrong time says so, and nothing is fetched.
    harness.click(*to);
    to->setProperty("text", QStringLiteral("tomorrow"));
    CHECK(to->property("invalid").toBool());
    harness.click(*mov::test::item_in(*content, "rangeFetch"));
    CHECK(mov::test::item_in(*content, "rangeProblem")->isVisible());
    CHECK(popover->property("visible").toBool());
    CHECK(rig.query.rangeIndex() == 0);
    // Fixed, it is.
    to->setProperty("text", QStringLiteral("2026-09-29 12:00"));
    harness.click(*mov::test::item_in(*content, "rangeFetch"));
    REQUIRE(mov::test::wait_until_closed(*popover));
    CHECK(rig.query.rangeIndex() == 4);
    CHECK(text_of(harness, "rangeField") ==
          QStringLiteral("Sep 27, 03:00 – Sep 29, 12:00"));
  }

  SECTION("days after today are off, with the reason") {
    QQuickItem* const calendar = mov::test::item_in(*content, "rangeCalendar");
    QQuickItem* const tomorrow = mov::test::item_in(*calendar, "day2");
    CHECK(mov::test::accessible_description(*tomorrow) ==
          QStringLiteral("After today"));
  }

  SECTION("Escape closes it, nothing applied") {
    harness.press_key(Qt::Key_Escape);
    REQUIRE(mov::test::wait_until_closed(*popover));
    CHECK(rig.query.rangeIndex() == 0);
  }
}

TEST_CASE("The Range calendar of an NDBC buoy starts in 1970",
          "[ui][details][query-bar]") {
  Rig rig{mov::test::providers::answer};
  QuickHarness harness;
  load(harness, rig);
  rig.select_buoy();
  QQuickItem* const range = field(harness, "rangeField");
  QObject* const popover =
      range->findChild<QObject*>(QStringLiteral("rangePopover"));
  REQUIRE(popover != nullptr);
  harness.click(*range);
  REQUIRE(mov::test::wait_until_opened(*popover));
  QQuickItem* const content = qobject_cast<QQuickItem*>(
      popover->property("contentItem").value<QObject*>());
  QQuickItem* const calendar = mov::test::item_in(*content, "rangeCalendar");
  CHECK(calendar->property("earliestDay").toInt() == 0);
  CHECK(calendar->property("earliestReason").toString() ==
        QStringLiteral("NDBC data begin in 1970"));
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
        QStringLiteral("m above MLLW, UTC"));
  QObject* const menu =
      button->findChild<QObject*>(QStringLiteral("unitsMenu"));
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
          return rig.details.unitLine() == QStringLiteral("ft above MLLW");
        },
        10s));
    CHECK(rig.fake.log->requests.size() == sent);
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
  // The default CO-OPS parameter, the datum, the range, whole.
  for (const char* const name :
       {"parameterField", "datumField", "rangeField"}) {
    const QQuickItem* const item = field(harness, name);
    const QString text = item->property("text").toString();
    INFO(name << ": " << text.toStdString());
    const QList<const QQuickItem*> labels = shown_texts(*item, text);
    REQUIRE(labels.size() == 1);
    CHECK_FALSE(labels.front()->property("truncated").toBool());
  }
  CHECK(text_of(harness, "parameterField") == QStringLiteral("Water level"));
  // The units line: the unit and datum whole, the zone as "UTC".
  const QQuickItem* const units = field(harness, "unitsButton");
  for (const QString& text :
       {QStringLiteral("m above MLLW"), QStringLiteral("· UTC")}) {
    INFO(text.toStdString());
    const QList<const QQuickItem*> labels = shown_texts(*units, text);
    REQUIRE(labels.size() == 1);
    CHECK_FALSE(labels.front()->property("truncated").toBool());
  }
}
