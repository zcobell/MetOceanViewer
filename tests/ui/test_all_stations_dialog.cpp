// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The dialog of "Compare all stations" (src/ui/qml/AllStationsDialog.qml) and
// its table (StationsTable.qml), and the way to them in the Shell.

#include <QByteArray>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QQuickItem>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <ranges>

#include "../app/all_stations_rig.hpp"
#include "control_checklist.hpp"
#include "mov/app/all_stations.hpp"
#include "mov/app/all_stations_table.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/side_panel_state.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/test/plain_text.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/station_ref.hpp"
#include "shell_rig.hpp"

namespace {

using mov::app::AllStationsTable;
using mov::test::item_named;
using mov::test::QuickHarness;
using mov::test::app::AllStationsRig;
using mov::test::app::asks_gauge;
using mov::test::app::at_gauge;
using mov::test::app::storm_asked_for;
using mov::test::providers::FakeResponse;
using mov::test::providers::HttpRequest;
using namespace std::chrono_literals;

const QByteArray dialog_alone = R"(
import QtQuick
import MetOceanViewer
import MetOceanViewer.Design
Item {
    id: scene
    required property AllStations stations
    property int exportsAsked: 0
    property int shiftsAsked: 0
    property bool small: false
    width: small ? Tokens.windowMinimumWidth : 1280
    height: small ? Tokens.windowMinimumHeight : 800
    AllStationsDialog {
        id: dialog
        stations: scene.stations
        focusFallback: fallback
        onExportRequested: scene.exportsAsked += 1
    }
    Connections {
        target: scene.stations
        function onShiftRequested() {
            scene.shiftsAsked += 1;
        }
    }
    Item {
        id: fallback
    }
}
)";

/// The dialog open on the rig's run.
struct Screen {
  explicit Screen(AllStationsRig& of, bool small = false) : rig{of} {
    static_cast<void>(mov::test::require_loaded(harness.load_source(
        dialog_alone, {{QStringLiteral("stations"),
                        QVariant::fromValue(static_cast<QObject*>(&rig.all))},
                       {QStringLiteral("small"), small}})));
    REQUIRE(harness.show());
    REQUIRE(QMetaObject::invokeMethod(
        &dialog(), "compareAll",
        Q_ARG(mov::app::LayerKey, mov::app::LayerKey{rig.coast})));
    REQUIRE(mov::test::wait_until_opened(dialog()));
    REQUIRE(rig.planned());
    frame();
  }
  [[nodiscard]] QObject& dialog() const {
    return *mov::test::popup_named(harness, "allStationsDialog");
  }
  [[nodiscard]] QQuickItem& in(const char* name) const {
    return *mov::test::item_in(
        *mov::test::part(dialog(), "contentItem")->parentItem(), name);
  }
  [[nodiscard]] QString text(const char* name) const {
    return in(name).property("text").toString();
  }
  /// The row that shows `gauge`.
  [[nodiscard]] QQuickItem& row_of(const QString& gauge) const {
    return in(QStringLiteral("stationsRow%1")
                  .arg(rig.row_of(gauge))
                  .toLatin1()
                  .constData());
  }
  [[nodiscard]] int current() const {
    return in("stationsList").property("currentIndex").toInt();
  }
  /// A frame, which lays out what changed.
  void frame() {
    rig.time.advance(0ms);
    static_cast<void>(harness.window().grabWindow());
  }
  void compare() {
    harness.click(in("compareButton"));
    REQUIRE(rig.all.running());
    REQUIRE(rig.until([this] { return not rig.all.running(); }));
    frame();
  }

  AllStationsRig& rig;
  QuickHarness harness;
};

/// How many items `list` has made.
[[nodiscard]] qsizetype made_in(QQuickItem& list) {
  QSet<QQuickItem*> seen;
  QList<QQuickItem*> items;
  mov::test::detail::collect_items(list, seen, items);
  return items.size();
}

[[nodiscard]] QString gauge(int i) { return QStringLiteral("Gauge %1").arg(i); }

}  // namespace

TEST_CASE("The dialog compares all stations", "[ui][all_stations]") {
  AllStationsRig rig{
      {at_gauge(0), at_gauge(1, 4.0), at_gauge(2)}, 3, storm_asked_for, 2};
  Screen screen{rig};
  CHECK(screen.dialog().property("title").toString() == rig.all.title());
  CHECK(screen.dialog().property("subtitle").toString() == rig.all.subtitle());
  const QQuickItem& button = screen.in("compareButton");
  CHECK(button.hasActiveFocus());
  CHECK(button.property("text").toString() == QStringLiteral("Compare"));
  CHECK(screen.text("downloadsText") == QStringLiteral("3 downloads"));
  CHECK(screen.text("compareHint") ==
        QString::fromUtf8("Leave out the run’s first days, while it settles."));
  CHECK_FALSE(screen.in("exportStationsButton").isEnabled());
  CHECK_FALSE(screen.in("stationsProgress").isVisible());
  // A row a gauge before anything came.
  const auto reason = [&screen](int i) {
    return mov::test::item_in(screen.row_of(gauge(i)), "stationReason")
        ->property("text")
        .toString();
  };
  CHECK(reason(0) == QString::fromUtf8("…"));
  CHECK_FALSE(mov::test::item_in(screen.row_of(gauge(0)), "stationReason")
                  ->isVisible());
  const QQuickItem& show = screen.in("showStationButton");
  CHECK_FALSE(show.isEnabled());

  screen.compare();
  CHECK(button.property("text").toString() == QStringLiteral("Download again"));
  CHECK(screen.text("downloadsText") == QStringLiteral("3 downloads"));
  CHECK(screen.text("stationsStatus") ==
        QStringLiteral("2 of 3 stations compared"));
  CHECK(screen.in("stationsDone").isVisible());
  const QString tree = screen.harness.accessibility_tree();
  INFO(tree.toStdString());
  CHECK(tree.contains(rig.text(gauge(1), AllStationsTable::SentenceRole)));

  SECTION("a click selects the station, and the dialog stays") {
    mov::test::click_as_shown(screen.harness, screen.row_of(gauge(1)));
    CHECK(rig.selection.station() ==
          mov::view::StationRef{
              mov::view::ProjectStationRef{.layer = rig.coast, .station = 1}});
    CHECK(mov::test::is_open(screen.dialog()));
    CHECK(screen.current() == rig.row_of(gauge(1)));
  }
  SECTION("the button at the foot shows the current station") {
    mov::test::click_as_shown(screen.harness, screen.row_of(gauge(1)));
    REQUIRE(show.isEnabled());
    mov::test::click_as_shown(screen.harness, show);
    CHECK(mov::test::wait_until_closed(screen.dialog()));
    CHECK(rig.selection.station() ==
          mov::view::StationRef{
              mov::view::ProjectStationRef{.layer = rig.coast, .station = 1}});
    // The numbers are there when it opens again.
    CHECK(rig.all.compared());
  }
  SECTION("so does a double click") {
    screen.frame();
    screen.harness.double_click(screen.row_of(gauge(1)));
    CHECK(mov::test::wait_until_closed(screen.dialog()));
  }
  SECTION("the button beside a reason asks for the shift") {
    const QQuickItem& row = screen.row_of(gauge(2));
    CHECK(
        mov::test::item_in(row, "stationReason")->property("text").toString() ==
        QStringLiteral("This gauge has no NAVD88."));
    mov::test::click_as_shown(screen.harness,
                              *mov::test::item_in(row, "stationWayOut"));
    CHECK(screen.harness.root().property("shiftsAsked").toInt() == 1);
    // The row is not pressed with it.
    CHECK_FALSE(rig.selection.station().has_value());
    // What opens now gives the focus back to the rows.
    CHECK(screen.in("stationsList").hasActiveFocus());
  }
  SECTION("the table can be saved") {
    mov::test::click_as_shown(screen.harness,
                              screen.in("exportStationsButton"));
    CHECK(screen.harness.root().property("exportsAsked").toInt() == 1);
  }
  SECTION("closed, it ends the job") {
    screen.harness.press_key(Qt::Key_Escape);
    CHECK(mov::test::wait_until_closed(screen.dialog()));
    CHECK_FALSE(rig.all.active());
  }
  SECTION("it goes with the run") {
    rig.projects.remove(rig.projects.count() - 1);
    CHECK(mov::test::wait_until_closed(screen.dialog()));
  }
}

TEST_CASE("The table of all stations by keys", "[ui][all_stations]") {
  AllStationsRig rig{
      {at_gauge(0), at_gauge(1, 4.0), at_gauge(2, 2.0), at_gauge(3, 1.0)}, 4};
  Screen screen{rig};
  screen.compare();
  QuickHarness& harness = screen.harness;
  REQUIRE(rig.gauges_shown() ==
          QStringList{gauge(1), gauge(2), gauge(3), gauge(0)});
  // Nothing is left to compare: the rows have the focus, as the button would
  // download everything again.
  const QQuickItem& list = screen.in("stationsList");
  REQUIRE(rig.until([&list] { return list.hasActiveFocus(); }));
  CHECK(screen.in("compareButton").isEnabled());
  // The head is one stop before them, and they are another.
  harness.press_key(Qt::Key_Backtab, Qt::ShiftModifier);
  QQuickItem& rmse = screen.in("stationsHead5");
  REQUIRE(rmse.hasActiveFocus());
  CHECK(mov::test::focused_name(harness) == QStringLiteral("Sort by RMSE"));
  CHECK(mov::test::accessible_description(rmse) ==
        QStringLiteral("Sorted, largest first"));
  mov::test::tab(harness);
  REQUIRE(list.hasActiveFocus());
  CHECK(screen.current() == 0);

  harness.press_key(Qt::Key_Down);
  harness.press_key(Qt::Key_Down);
  CHECK(screen.current() == 2);
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  CHECK(mov::test::is_open(screen.dialog()));
  CHECK(rig.selection.station() ==
        mov::view::StationRef{
            mov::view::ProjectStationRef{.layer = rig.coast, .station = 3}});
  harness.press_key(Qt::Key_End);
  CHECK(screen.current() == 3);
  harness.press_key(Qt::Key_Home);
  CHECK(screen.current() == 0);

  // Sorted by another column, one stays at the gauge.
  harness.press_key(Qt::Key_Backtab, Qt::ShiftModifier);
  REQUIRE(rmse.hasActiveFocus());
  for (int i = 0; i < 9; ++i) {
    harness.press_key(Qt::Key_Left);
  }
  REQUIRE(screen.in("stationsHead0").hasActiveFocus());
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  CHECK(rig.gauges_shown() ==
        QStringList{gauge(0), gauge(1), gauge(2), gauge(3)});
  CHECK(screen.current() == 1);
  CHECK(mov::test::accessible_description(screen.in("stationsHead0")) ==
        QStringLiteral("Sorted, smallest first"));
  harness.press_key(Qt::Key_Return);
  CHECK(rig.gauges_shown() ==
        QStringList{gauge(3), gauge(2), gauge(1), gauge(0)});
  CHECK(screen.current() == 2);

  // Enter on a row shows its station, and the table is out of the way.
  mov::test::tab(harness);
  REQUIRE(list.hasActiveFocus());
  harness.press_key(Qt::Key_Return);
  CHECK(mov::test::wait_until_closed(screen.dialog()));
  CHECK(rig.selection.station() ==
        mov::view::StationRef{
            mov::view::ProjectStationRef{.layer = rig.coast, .station = 1}});
}

TEST_CASE("The dialog while it compares", "[ui][all_stations]") {
  AllStationsRig rig{{at_gauge(0), at_gauge(1)}, 2, [](const HttpRequest& r) {
                       FakeResponse response = storm_asked_for(r);
                       if (asks_gauge(r, 1)) {
                         response.when = mov::test::providers::Hang{};
                       }
                       return response;
                     }};
  Screen screen{rig};
  const QQuickItem& button = screen.in("compareButton");
  screen.harness.press_key(Qt::Key_Return);
  REQUIRE(rig.until_told([&rig] { return rig.all.progress() == 0.5; }));
  screen.frame();
  CHECK(button.property("text").toString() == QStringLiteral("Cancel"));
  CHECK(screen.in("stationsProgress").isVisible());
  CHECK(screen.in("stationsProgress").property("value").toDouble() == 0.5);
  CHECK_FALSE(screen.in("compareFrom").isEnabled());
  CHECK(mov::test::item_in(screen.row_of(gauge(1)), "stationReason")
            ->property("text")
            .toString() == QString::fromUtf8("…"));
  CHECK(screen.text("stationsStatus") ==
        QStringLiteral("Comparing: 1 of 2 done"));
  screen.harness.press_key(Qt::Key_Return);
  CHECK_FALSE(rig.all.running());
  CHECK(button.hasActiveFocus());
  CHECK_FALSE(screen.in("stationsDone").isVisible());
}

TEST_CASE("The time to compare is typed or picked", "[ui][all_stations]") {
  AllStationsRig rig{{at_gauge(0)}, 1};
  Screen screen{rig};
  QQuickItem& from = screen.in("compareFrom");
  CHECK(from.property("text").toString() == rig.all.fromText());
  from.forceActiveFocus(Qt::TabFocusReason);
  QMetaObject::invokeMethod(&from, "selectAll");
  mov::test::type_text(screen.harness, QStringLiteral("soon"));
  CHECK(rig.all.fromText() == QStringLiteral("soon"));
  CHECK(from.property("invalid").toBool());
  CHECK(screen.text("compareHint") == rig.all.fromProblem());
  CHECK(mov::test::accessible_description(from).startsWith(
      rig.all.fromProblem()));
  CHECK_FALSE(screen.in("compareButton").isEnabled());
  // Enter compares when that can be done.
  screen.harness.press_key(Qt::Key_Return);
  CHECK_FALSE(rig.all.running());
  QMetaObject::invokeMethod(&from, "selectAll");
  mov::test::type_text(screen.harness, QStringLiteral("Sep 15, 2020 00:00"));
  CHECK_FALSE(from.property("invalid").toBool());
  REQUIRE(rig.until([&rig] { return rig.all.canStart(); }));
  screen.harness.press_key(Qt::Key_Return);
  CHECK(rig.all.running());
  // The field is off while it compares: the button has the focus, and then the
  // rows.
  REQUIRE(rig.until([&rig] { return not rig.all.running(); }));
  CHECK(rig.until(
      [&screen] { return screen.in("stationsList").hasActiveFocus(); }));
  screen.harness.press_key(Qt::Key_Escape);
  CHECK(mov::test::wait_until_closed(screen.dialog()));
}

TEST_CASE("The dialog in the smallest window", "[ui][all_stations]") {
  AllStationsRig rig{{at_gauge(0), at_gauge(1)}, 2, storm_asked_for, 1};
  Screen screen{rig, true};
  screen.compare();
  const QQuickItem& frame =
      *mov::test::part(screen.dialog(), "contentItem")->parentItem();
  const double right = frame.mapToScene({frame.width(), 0.0}).x();
  for (const char* const name :
       {"exportStationsButton", "compareButton", "downloadsText",
        "stationWayOut", "stationsHead7", "stationNote", "showStationButton"}) {
    CAPTURE(name);
    const QQuickItem& item = screen.in(name);
    CHECK(item.mapToScene({item.width(), 0.0}).x() <= right);
  }
  // The longest reason and its button beside each other.
  const QQuickItem& row = screen.row_of(gauge(1));
  const QQuickItem& reason = *mov::test::item_in(row, "stationReason");
  CHECK(reason.width() >= reason.implicitWidth());
}

TEST_CASE("A run without gauges near shows why", "[ui][all_stations]") {
  AllStationsRig rig{{{.name = "Far", .lat = 45.0}}, 1};
  const Screen screen{rig};
  CHECK(screen.in("stationsEmpty").isVisible());
  CHECK(screen.text("stationsEmpty") == rig.all.emptyText());
  CHECK_FALSE(screen.in("compareButton").isEnabled());
}

TEST_CASE("A run's menu opens the dialog, and the shift over it",
          "[ui][all_stations]") {
  const mov::test::ScratchDir dir;
  mov::test::ShellRig rig{dir.path()};
  mov::app::AppState& state = rig.state();
  state.sidePanel()->setOpen(true);
  mov::app::ProjectLayerListModel& projects = *state.projectLayers();
  const mov::view::LayerId layer = mov::test::app::add_table(
      projects, mov::test::app::run_table(), QStringLiteral("Coarse mesh"));
  REQUIRE(mov::test::drive_until(
      [&rig] {
        return rig.harness.find(QStringLiteral("projectRow0")) != nullptr;
      },
      5s));
  auto* const menu = item_named(rig.harness, "projectRow0")
                         ->findChild<QObject*>("projectMenu");
  REQUIRE(menu != nullptr);
  auto* const entry = menu->findChild<QQuickItem*>("compareAll");
  REQUIRE(entry != nullptr);
  // Only of a model's run.
  CHECK_FALSE(entry->property("visible").toBool());
  projects.setModel(0, true);
  rig.harness.click(*mov::test::item_in(*item_named(rig.harness, "projectRow0"),
                                        "menuButton"));
  REQUIRE(mov::test::wait_until_opened(*menu));
  CHECK(entry->property("text").toString() ==
        QString::fromUtf8("Compare all stations…"));
  rig.harness.click(*entry);
  const QObject& dialog =
      *mov::test::popup_named(rig.harness, "allStationsDialog");
  REQUIRE(mov::test::wait_until_opened(dialog));
  CHECK(dialog.property("title").toString() ==
        QString::fromUtf8("Coarse mesh · All stations"));

  Q_EMIT state.allStations()->shiftRequested(mov::app::LayerKey{layer});
  const QObject& shift = *mov::test::popup_named(rig.harness, "shiftDialog");
  REQUIRE(mov::test::wait_until_opened(shift));
  CHECK(mov::test::is_open(dialog));
  rig.harness.press_key(Qt::Key_Escape);
  REQUIRE(mov::test::wait_until_closed(shift));
  CHECK(mov::test::is_open(dialog));

  Q_EMIT state.allStations()->unitsRequested(mov::app::LayerKey{layer});
  const QObject& units = *mov::test::popup_named(rig.harness, "unitsDialog");
  REQUIRE(mov::test::wait_until_opened(units));
  rig.harness.press_key(Qt::Key_Escape);
  REQUIRE(mov::test::wait_until_closed(units));
}

// What the table costs with a run of 5,000 stations: its first frame, a sort
// and a page further.
TEST_CASE("The table of 5,000 stations", "[.][benchmark][many_stations]") {
  constexpr std::size_t count = 5'000;
  AllStationsRig rig{
      mov::core::to_vector(
          std::views::iota(std::size_t{0}, count) |
          std::views::transform([](std::size_t i) { return at_gauge(i); })),
      count};
  Screen screen{rig};
  QQuickItem& list = screen.in("stationsList");
  CHECK(list.property("count").toInt() == static_cast<int>(count));
  // Only those in view are made, and what the list keeps to use again.
  const auto made = made_in(list);
  CAPTURE(made);
  CHECK(made < 3'000);
  QuickHarness& harness = screen.harness;
  BENCHMARK("sort and draw") {
    rig.all.table()->sortBy(AllStationsTable::Column::Distance);
    return harness.window().grabWindow();
  };
  BENCHMARK("a page further") {
    list.setProperty("contentY", list.property("contentY").toDouble() + 500.0);
    return harness.window().grabWindow();
  };
  BENCHMARK("the same frame again") { return harness.window().grabWindow(); };
}
