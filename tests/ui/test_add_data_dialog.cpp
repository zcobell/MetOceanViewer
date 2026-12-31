// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Add data dialog in the Shell (src/ui/qml/AddDataDialog.qml,
// AddFileList.qml, AddDataPane.qml and the fields of each form;
// docs/phase6-design.md §2.1): the list and its keys, the pane of the selected
// file, Add and Add all, and where the focus goes. What the forms make of an
// entry is tests/app/test_add_data.cpp's.

#include <QColor>
#include <QList>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "control_checklist.hpp"
#include "legacy_session_fixtures.hpp"
#include "mov/app/add_data.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/hwm_options.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/run_options.hpp"
#include "mov/app/selected_file.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/add_data.hpp"
#include "save_frame.hpp"
#include "shell_rig.hpp"

using namespace mov::test;
using namespace std::chrono_literals;

namespace {

QUrl url_of(const std::filesystem::path& path) {
  return QUrl::fromLocalFile(QString::fromStdU16String(path.u16string()));
}
QUrl fixture_url(std::string_view relative) {
  return url_of(fixture(relative));
}

/// The Shell with the dialog open on `files` of tests/fixtures, each as far as
/// it gets without the user.
struct DialogRig {
  /// Whether the files open the dialog, or whoever derives from this.
  enum class Open : bool { now, later };
  explicit DialogRig(std::initializer_list<std::string_view> files,
                     ShellWindow size = ShellWindow::usual,
                     Open open = Open::now)
      : shell{dir.path(), size} {
    if (open == Open::later) {
      return;
    }
    QList<QUrl> urls;
    for (const std::string_view file : files) {
      urls.push_back(fixture_url(file));
    }
    add().addFiles(urls);
    settle();
    REQUIRE(wait_until_opened(dialog()));
  }

  [[nodiscard]] QuickHarness& harness() { return shell.harness; }
  [[nodiscard]] mov::app::AddData& add() { return *shell.state().addData(); }
  [[nodiscard]] QObject& dialog() {
    return *popup_named(harness(), "addDataDialog");
  }
  [[nodiscard]] QQuickItem& item(const char* name) {
    return *made_item_in(*part(dialog(), "contentItem"), name);
  }
  /// Row `row` of the list, as it is pressed.
  [[nodiscard]] QQuickItem& row(int row) {
    return *item_in(item(("addFile" + std::to_string(row)).c_str()),
                    "openFile");
  }
  [[nodiscard]] QString text(const char* name) {
    return item(name).property("text").toString();
  }
  [[nodiscard]] mov::app::RunOptions& run() { return *add().run(); }
  /// The calendar of the start of a run.
  [[nodiscard]] QObject& start_calendar() {
    auto* const popover =
        item("startDate")
            .findChild<QObject*>(QStringLiteral("calendarPopover"));
    REQUIRE(popover != nullptr);
    return *popover;
  }
  /// The line under a field of a run.
  [[nodiscard]] QString note(const char* name) {
    return item_in(item(name), "note")->property("text").toString();
  }
  /// Waits until the stations have been looked at, with what `note` says.
  void look(const char* name) {
    REQUIRE(drive_until(
        [&] {
          return not note(name).isEmpty() and
                 note("crsNote") != QStringLiteral("Looking at the stations…");
        },
        30s));
  }
  void settle() {
    REQUIRE(drive_until([&] { return add().pendingCount() == 0; }, 30s));
  }

  ScratchDir dir;
  ShellRig shell;
};

constexpr std::string_view marks = "io/hwm/hwm_header.csv";
constexpr std::string_view more_marks = "io/hwm/hwm_dry_marks.csv";
constexpr std::string_view broken = "io/imeds/bad_date.imeds";
constexpr std::string_view gauges = "io/imeds/msl_small.imeds";
constexpr std::string_view levels = "io/adcirc/legacy/fort.61";
constexpr std::string_view currents = "io/adcirc/legacy/fort.62";
constexpr std::string_view stations = "io/adcirc/legacy/stations.csv";
/// A list of as many, on the coast of Carolina, whose format it does not keep.
constexpr std::string_view latitude_first = "3\n 36 -76\n 37 -75\n 38 -74\n";

}  // namespace

TEST_CASE("A file of marks is added from its pane", "[ui][add_data]") {
  const auto size = GENERATE(ShellWindow::usual, ShellWindow::narrowest);
  DialogRig rig{{marks, gauges}, size};
  QuickHarness& harness = rig.harness();
  CHECK(rig.dialog().property("subtitle").toString() ==
        QStringLiteral("1 file needs options · 1 added"));
  CHECK(rig.text("paneTitle") == QStringLiteral("hwm_header.csv"));
  CHECK(rig.text("paneKind") == QStringLiteral("High-water marks"));
  CHECK(rig.item("hwmFields").isVisible());
  CHECK_FALSE(rig.item("paneStatus").isVisible());
  CHECK(rig.text("doneButton") == QStringLiteral("Close"));
  // Everything is inside the window.
  for (const char* const name : {"addButton", "addMoreButton", "hwmUnit"}) {
    INFO(name);
    const QQuickItem& item = rig.item(name);
    CHECK(harness.window().contentItem()->contains(
        item.mapToScene({item.width(), item.height()})));
  }
  click_as_shown(harness, *container_item(rig.item("hwmUnit"), 0));
  CHECK(rig.add().marks()->unitIndex() == 0);
  click_as_shown(harness, rig.item("addButton"));
  rig.settle();
  CHECK(rig.shell.state().projectLayers()->count() == 2);
  // Nothing is asked any more: Done, and the pane says how it went.
  CHECK(rig.text("doneButton") == QStringLiteral("Done"));
  CHECK_FALSE(rig.item("addButton").isEnabled());
  CHECK_FALSE(rig.item("hwmFields").isVisible());
  CHECK(rig.text("paneStatus") == QStringLiteral("Added, with a warning"));
  CHECK(rig.item("message").isVisible());
  CHECK(is_open(rig.dialog()));
}

TEST_CASE("Add data's dialog by keys and to a screen reader",
          "[ui][add_data]") {
  DialogRig rig{{broken, marks, more_marks}, ShellWindow::narrowest};
  QuickHarness& harness = rig.harness();
  const QString tree = harness.accessibility_tree();
  INFO(tree.toStdString());
  CHECK(tree.contains(QStringLiteral("List \"Files\"")));
  CHECK(tree.contains(QStringLiteral("ListItem \"hwm_header.csv\" selected")));
  CHECK(tree.contains(QStringLiteral("Heading \"hwm_header.csv\"")));
  CHECK(tree.contains(QStringLiteral("Grouping \"Unit of the heights\"")));
  CHECK(accessible_description(rig.row(1)) ==
        QStringLiteral("High-water marks · Needs options"));

  // The list is one stop, its selected row; the arrows go to another.
  tab_to(harness, rig.row(1));
  CHECK(focus_ring_shown(rig.row(1)));
  harness.press_key(Qt::Key_Up);
  CHECK(rig.row(0).hasActiveFocus());
  CHECK(rig.add().selected()->row() == 0);
  CHECK(rig.item("message").isVisible());
  CHECK_FALSE(rig.item("addButton").isEnabled());
  harness.press_key(Qt::Key_Up);
  CHECK(rig.row(0).hasActiveFocus());
  harness.press_key(Qt::Key_End);
  CHECK(rig.row(2).hasActiveFocus());
  harness.press_key(Qt::Key_Home);
  harness.press_key(Qt::Key_Down);
  CHECK(rig.row(1).hasActiveFocus());
  // Then the pane's fields, and the footer.
  tab(harness);
  CHECK(focused_name(harness) == QStringLiteral("m"));
  harness.press_key(Qt::Key_Left);
  CHECK(rig.add().marks()->unitIndex() == 0);
  CHECK(tab_through(harness, 5) ==
        QStringList{QStringLiteral("More"), QStringLiteral("Add more…"),
                    QStringLiteral("Close"), QStringLiteral("Add all"),
                    QStringLiteral("Add")});
  harness.press_key(Qt::Key_Return);
  // The next one's options are complete: Add keeps the focus.
  CHECK(rig.add().selected()->row() == 2);
  CHECK(rig.item("addButton").hasActiveFocus());
  harness.press_key(Qt::Key_Return);
  // Nothing more to add: the focus goes to Done, which Return presses.
  CHECK(rig.item("doneButton").hasActiveFocus());
  CHECK(focus_ring_shown(rig.item("doneButton")));
  rig.settle();
  CHECK(rig.shell.state().projectLayers()->count() == 2);
  harness.press_key(Qt::Key_Return);
  CHECK(wait_until_closed(rig.dialog()));
}

TEST_CASE("The classes of marks are under More", "[ui][add_data][marks]") {
  const auto size = GENERATE(ShellWindow::usual, ShellWindow::narrowest);
  DialogRig rig{{marks}, size};
  QuickHarness& harness = rig.harness();
  const QQuickItem& more = rig.item("hwmMore");
  CHECK_FALSE(rig.item("hwmClassLimits").isVisible());
  tab_to(harness, more);
  harness.press_key(Qt::Key_Space);
  CHECK(rig.item("hwmClassLimits").isVisible());
  CHECK(tab_through(harness, 2) ==
        QStringList{QStringLiteral("Reset the classes"),
                    QStringLiteral("Limit 1 of 7, m")});
  // The first limit above the second: Add waits, and the field says why.
  QQuickItem& second = rig.item("limit1");
  harness.press_key(Qt::Key_A, Qt::ControlModifier);
  harness.press_key(Qt::Key_1, Qt::NoModifier, QStringLiteral("1"));
  CHECK(second.property("invalid").toBool());
  CHECK_FALSE(rig.text("limitProblem1").isEmpty());
  CHECK(accessible_description(second) == rig.text("limitProblem1"));
  CHECK_FALSE(rig.item("addButton").isEnabled());
  // What is wrong stays in sight.
  click_as_shown(harness, more);
  CHECK(rig.item("hwmClassLimits").isVisible());
  click_as_shown(harness, rig.item("resetClasses"));
  CHECK(rig.item("addButton").isEnabled());
  CHECK_FALSE(rig.item("hwmClassLimits").isVisible());
}

TEST_CASE("A file under way is cancelled in its row", "[ui][add_data]") {
  GlobalPool pool{2};
  DialogRig rig{{marks}};
  CHECK_FALSE(item_in(rig.item("addFile0"), "cancelButton")->isVisible());
  pool.hold(2);
  REQUIRE(drive_until([&] { return pool.holding() == 2; }, 30s));
  click_as_shown(rig.harness(), rig.item("addButton"));
  const QQuickItem& cancel = *item_in(rig.item("addFile0"), "cancelButton");
  REQUIRE(cancel.isVisible());
  CHECK(rig.item("progress").isVisible());
  click_as_shown(rig.harness(), cancel);
  // Back at its options.
  CHECK(rig.item("hwmFields").isVisible());
  CHECK_FALSE(cancel.isVisible());
  pool.release();
}

TEST_CASE("An output of ADCIRC is added by keys", "[ui][add_data][run]") {
  const auto size = GENERATE(ShellWindow::usual, ShellWindow::narrowest);
  DialogRig rig{{levels}, size};
  QuickHarness& harness = rig.harness();
  CHECK(rig.text("paneKind") ==
        QStringLiteral("ADCIRC ASCII · 3 stations · 144 times, 10 min apart"));
  CHECK_FALSE(rig.item("addButton").isEnabled());
  CHECK_FALSE(rig.item("shareBox").isVisible());
  CHECK_FALSE(rig.item("exchangeBox").isVisible());

  tab_to(harness, *container_item(rig.item("kindChoice"), 0));
  tab(harness);
  CHECK(focused_name(harness) == QStringLiteral("Choose the station file"));
  // It asks for the chooser, and the answer is the user's file.
  const int asked = rig.shell.counter("stationFileRequests");
  harness.press_key(Qt::Key_Return);
  CHECK(rig.shell.counter("stationFileRequests") == asked + 1);
  rig.run().chooseStationFile(fixture_url(stations));
  CHECK(rig.text("stationFileName") == QStringLiteral("stations.csv"));
  rig.look("stationFileNote");
  CHECK(accessible_description(rig.item("chooseStationFile"))
            .startsWith(QStringLiteral("stations.csv\n3 stations")));

  tab(harness);
  CHECK(rig.item("crsField").hasActiveFocus());
  tab(harness);
  // In degrees a run is in metric units.
  CHECK(rig.item("unitsField").hasActiveFocus());
  CHECK(accessible_description(rig.item("unitsField")) ==
        QStringLiteral("Metric"));
  tab(harness);
  CHECK(rig.item("datumField").hasActiveFocus());
  CHECK(accessible_description(rig.item("datumField")) ==
        QStringLiteral("Choose"));
  harness.press_key(Qt::Key_Down);
  CHECK(rig.run().datumIndex() == 0);
  harness.press_key(Qt::Key_Down);
  CHECK(rig.run().datumIndex() == 1);
  tab(harness);
  CHECK(rig.item("startDate").hasActiveFocus());
  type_text(harness, QStringLiteral("Sep 5, 2004"));
  tab(harness);
  CHECK(focused_name(harness) == QStringLiteral("Open the calendar"));
  tab(harness);
  CHECK(rig.item("startTime").hasActiveFocus());
  // It has the usual one.
  CHECK(rig.item("startTime").property("text").toString() ==
        QStringLiteral("00:00"));
  harness.press_key(Qt::Key_A, Qt::ControlModifier);
  type_text(harness, QStringLiteral("06:00"));
  CHECK(rig.note("startNote").startsWith(QStringLiteral("The data then")));
  // What is typed can be reached and read in the smallest window too.
  const QQuickItem& time = rig.item("startTime");
  CHECK(harness.window().contentItem()->contains(
      time.mapToScene({time.width(), time.height()})));
  REQUIRE(rig.item("addButton").isEnabled());
  tab_to(harness, rig.item("addButton"));
  harness.press_key(Qt::Key_Return);
  rig.settle();
  CHECK(rig.shell.state().projectLayers()->count() == 1);
}

TEST_CASE("The start of a run is chosen on a calendar", "[ui][add_data][run]") {
  const auto size = GENERATE(ShellWindow::usual, ShellWindow::narrowest);
  DialogRig rig{{levels}, size};
  QuickHarness& harness = rig.harness();
  rig.run().setStartDate(QStringLiteral("Sep 5, 2004"));
  const QQuickItem& button = *item_in(rig.item("startDate"), "calendarButton");
  const QObject& popover = rig.start_calendar();
  tab_to(harness, button);
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  REQUIRE(wait_until_opened(popover));
  // At the date of the field, which is marked, and inside the window.
  const QQuickItem& content = *part(popover, "contentItem");
  CHECK(item_in(content, "calendarTitle")->property("text").toString() ==
        QStringLiteral("September 2004"));
  CHECK(item_in(content, "day5")->property("isEnd").toBool());
  check_in_window(harness, popover);

  SECTION("a day is written as the field has it, and the focus goes back") {
    harness.press_key(Qt::Key_Right);
    harness.press_key(Qt::Key_Return);
    REQUIRE(wait_until_closed(popover));
    CHECK(rig.run().startDate() == QStringLiteral("Sep 6, 2004"));
    CHECK(rig.text("startDate") == QStringLiteral("Sep 6, 2004"));
    CHECK(button.hasActiveFocus());
    CHECK(focus_ring_shown(button));
  }
  SECTION("Escape closes the calendar only") {
    harness.press_key(Qt::Key_Escape);
    REQUIRE(wait_until_closed(popover));
    CHECK(rig.run().startDate() == QStringLiteral("Sep 5, 2004"));
    CHECK(button.hasActiveFocus());
  }
  SECTION("so does a press outside") {
    harness.click(rig.row(0));
    REQUIRE(wait_until_closed(popover));
    CHECK(rig.run().startDate() == QStringLiteral("Sep 5, 2004"));
  }
  CHECK(is_open(rig.dialog()));
}

TEST_CASE("The calendar of a start that is no date opens at today",
          "[ui][add_data][run]") {
  DialogRig rig{{levels}};
  const QString text = GENERATE(QString{}, QStringLiteral("soon"));
  rig.run().setStartDate(text);
  const QObject& popover = rig.start_calendar();
  rig.harness().click(*item_in(rig.item("startDate"), "calendarButton"));
  REQUIRE(wait_until_opened(popover));
  const QQuickItem& calendar = *part(popover, "contentItem");
  CHECK(calendar.property("highlightedDay").toInt() == rig.run().today());
  CHECK_FALSE(calendar.property("rangeStart").isValid());
  // Opening it answers nothing.
  CHECK(rig.run().startDate() == text);
}

TEST_CASE("A wrong answer of a run is marked, in the pane and in the list",
          "[ui][add_data][run]") {
  DialogRig rig{{levels}, ShellWindow::narrowest};
  QuickHarness& harness = rig.harness();
  rig.run().chooseStationFile(fixture_url(stations));
  rig.look("crsNote");
  QQuickItem& field = rig.item("crsField");
  CHECK_FALSE(field.property("invalid").toBool());
  tab_to(harness, field);
  harness.press_key(Qt::Key_A, Qt::ControlModifier);
  type_text(harness, QStringLiteral("26916"));
  // Nothing is said of what is typed until it was looked at.
  REQUIRE(drive_until([&] { return field.property("invalid").toBool(); }, 30s));
  CHECK(border_of(*item_in(field, "fieldBackground"))
            ->property("color")
            .value<QColor>() == token_color(harness, "danger"));
  CHECK(accessible_description(field) == rig.note("crsNote"));
  CHECK(field.hasActiveFocus());
  CHECK(field.property("text").toString() == QStringLiteral("26916"));
  CHECK(accessible_description(rig.row(0)) ==
        QStringLiteral("ADCIRC ASCII · Check the options"));
  CHECK_FALSE(rig.item("addButton").isEnabled());
}

TEST_CASE("The files of a run share their answers", "[ui][add_data][run]") {
  DialogRig rig{{levels, currents}};
  QuickHarness& harness = rig.harness();
  // The pane is with the one that was looked into first, whichever that was.
  click_as_shown(harness, rig.row(0));
  const QQuickItem& share = rig.item("shareBox");
  REQUIRE(share.isVisible());
  CHECK(share.property("checked").toBool());
  rig.run().setStartDate(QStringLiteral("Sep 5, 2004"));
  CHECK(rig.text("shareValues").contains(QStringLiteral("Sep 5, 2004")));
  click_as_shown(harness, rig.row(1));
  CHECK(rig.item("startDate").property("text").toString() ==
        QStringLiteral("Sep 5, 2004"));
  // An output of currents has no datum.
  CHECK_FALSE(rig.item("datumField").isVisible());
  tab_to(harness, share);
  harness.press_key(Qt::Key_Space);
  CHECK_FALSE(rig.run().share());
}

TEST_CASE("The stations of a run that are in doubt are told, and turned",
          "[ui][add_data][run]") {
  DialogRig rig{{levels}, ShellWindow::narrowest};
  QuickHarness& harness = rig.harness();
  write_bytes(rig.dir / "east.txt", latitude_first);
  rig.run().chooseStationFile(url_of(rig.dir / "east.txt"));
  rig.look("crsNote");
  const QQuickItem& box = rig.item("exchangeBox");
  REQUIRE(box.isVisible());
  // A doubt, and no error: the field says it, unmarked.
  CHECK_FALSE(rig.item("crsField").property("invalid").toBool());
  CHECK(accessible_description(rig.item("crsField")) == rig.note("crsNote"));
  CHECK(rig.note("crsNote").contains(QStringLiteral("may be exchanged")));
  tab_to(harness, box);
  harness.press_key(Qt::Key_Space);
  CHECK(rig.run().exchanged());
  CHECK(box.hasActiveFocus());
  rig.look("crsNote");
  CHECK(rig.note("crsNote").contains(QStringLiteral("36.000° N, 76.000° W")));
  CHECK_FALSE(rig.note("crsNote").contains(QStringLiteral("exchanged")));
}

namespace {

/// The Shell with a session of MetOceanViewer 4 dropped on it: a gauge that is
/// there, a run whose shift is asked about, a file that is gone and one on
/// another computer.
struct SessionRig : DialogRig {
  explicit SessionRig(ShellWindow size) : DialogRig{{}, size, Open::later} {
    const auto put = [&](std::string_view from, const char* name) {
      std::filesystem::copy_file(fixture(from), dir / name);
    };
    put(gauges, "gauges.imeds");
    put(levels, "fort.61");
    put(stations, "stations.csv");
    const ncgen::SessionNc session{
        .files = {"gauges.imeds", "fort.61", "gone/wind.imeds",
                  "//server.invalid/runs/gauges.imeds"},
        .names = {"Pensacola", "Ivan", "Wind", "Copy"},
        .colors = {"#0a64ff", "#d02020", "blue-ish", "#208020"},
        .kinds = {4, -99992, 4, 4},
        .cold_starts = std::vector<std::string>(4, "2004-09-05 06:00:00"),
        .station_files = {"", "stations.csv", "", ""},
        .x_shifts = {0, -5, 0, 0},
        .y_shifts = std::vector<double>(4, 0.0),
        .multipliers = {1.05, 1, 1, 1},
        .shown = std::vector<double>(4, 1.0),
        .epsg = std::vector<double>(4, 4326.0),
        .dflow_variables = std::vector<std::string>(4, ""),
        .layers = std::vector<double>(4, 1.0),
        .line_styles = std::vector<double>(4, 1.0)};
    ncgen::make_session_nc(dir / "storm.mvs", session);
    add().addFiles({url_of(dir / "storm.mvs")});
    settle();
    REQUIRE(wait_until_opened(dialog()));
  }
};

/// The Shell with `session` dropped on it, which lies in a folder with nothing
/// else.
struct FarRig : DialogRig {
  explicit FarRig(const ncgen::SessionNc& session)
      : DialogRig{{}, ShellWindow::usual, Open::later} {
    ncgen::make_session_nc(dir / "storm.mvs", session);
    add().addFiles({url_of(dir / "storm.mvs")});
    settle();
    REQUIRE(wait_until_opened(dialog()));
  }
};

}  // namespace

TEST_CASE("A double click opens one file of another computer",
          "[ui][add_data][session_import]") {
  FarRig rig{
      {.files = {"//one.invalid/runs/a.imeds", "//two.invalid/runs/b.imeds"},
       .names = {"A", "B"},
       .colors = {"#0a64ff", "#d02020"},
       .kinds = {4, 4},
       .cold_starts = std::vector<std::string>(2, "2004-09-05 06:00:00"),
       .station_files = {"", ""},
       .x_shifts = {0, 0},
       .y_shifts = {0, 0},
       .multipliers = {1, 1},
       .shown = {1, 1},
       .epsg = {4326, 4326},
       .dflow_variables = {"", ""},
       .layers = {1, 1},
       .line_styles = {1, 1}}};
  QuickHarness& harness = rig.harness();
  // The pane chose the first by itself.
  REQUIRE(rig.add().selected()->row() == 1);
  const QQuickItem& open = rig.item("openAnyway");
  REQUIRE(open.isVisible());
  click_as_shown(harness, rig.item("paneTitle"));  // drawn, and nothing pressed
  harness.double_click(open);
  CHECK(rig.add().selected()->row() == 1);
  const auto& files = rig.add().files()->files();
  CHECK(files[2].status == mov::view::AddStatus::elsewhere);
  rig.settle();
  CHECK(files[2].status == mov::view::AddStatus::elsewhere);
  // Nobody answered: the pane says so, and both offers are there still.
  CHECK(open.isVisible());
  CHECK(rig.item("lookInFolder").isVisible());
}

TEST_CASE("A double click on Add adds one file, and closes nothing",
          "[ui][add_data]") {
  const bool another = GENERATE(false, true);
  CAPTURE(another);
  DialogRig rig{{marks}};
  QuickHarness& harness = rig.harness();
  if (another) {
    rig.add().addFiles({fixture_url(more_marks)});
    rig.settle();
    rig.add().selected()->choose(0);
  }
  click_as_shown(harness, *container_item(rig.item("hwmUnit"), 0));
  const QQuickItem& button = rig.item("addButton");
  const double at = button.mapToScene({0, 0}).x();
  REQUIRE(button.isEnabled());
  click_as_shown(harness, rig.item("paneTitle"));
  harness.double_click(button);
  rig.settle();
  CHECK(is_open(rig.dialog()));
  CHECK(rig.shell.state().projectLayers()->count() == 1);
  // The buttons are where they were.
  click_as_shown(harness, rig.item("paneTitle"));
  CHECK(button.isVisible());
  CHECK(rig.item("addAllButton").isVisible());
  CHECK(button.mapToScene({0, 0}).x() == at);
}

TEST_CASE("The shift of an imported run is asked by keys",
          "[ui][add_data][session_import]") {
  const auto size = GENERATE(ShellWindow::usual, ShellWindow::narrowest);
  SessionRig rig{size};
  QuickHarness& harness = rig.harness();
  // The run needs options, so the pane has it.
  CHECK(rig.text("paneTitle") == QStringLiteral("Ivan (fort.61)"));
  QQuickItem& list = rig.item("shiftChoice");
  REQUIRE(list.isVisible());
  CHECK(rig.text("shiftQuestion")
            .startsWith(QStringLiteral("This run is shifted by")));
  const QString tree = harness.accessibility_tree();
  INFO(tree.toStdString());
  CHECK(tree.contains(QStringLiteral("Yes, it corrected the time zone")));
  CHECK_FALSE(rig.item("addButton").isEnabled());
  rig.run().chooseDatum(1);
  rig.look("crsNote");
  CHECK_FALSE(rig.item("addButton").isEnabled());
  // Nothing is chosen, and the keys choose.
  const QQuickItem& yes = *container_item(list, 0);
  QQuickItem& no = *container_item(list, 1);
  CHECK(accessible_description(no) ==
        QStringLiteral("The run starts on Sep 5, 2004 01:00 UTC."));
  tab_to(harness, yes);
  harness.press_key(Qt::Key_Space);
  CHECK(rig.run().shiftIndex() == 0);
  harness.press_key(Qt::Key_Down);
  CHECK(rig.run().shiftIndex() == 1);
  CHECK(no.hasActiveFocus());
  CHECK(rig.item("addButton").isEnabled());
}

TEST_CASE("The files of a session that are not here",
          "[ui][add_data][session_import]") {
  const auto size = GENERATE(ShellWindow::usual, ShellWindow::narrowest);
  SessionRig rig{size};
  QuickHarness& harness = rig.harness();
  CHECK(accessible_description(rig.row(3)) == QStringLiteral("Not found"));
  click_as_shown(harness, rig.row(3));
  REQUIRE(rig.item("lookInFolder").isVisible());
  CHECK_FALSE(rig.item("openAnyway").isVisible());
  tab_to(harness, rig.item("lookInFolder"));
  harness.press_key(Qt::Key_Space);
  CHECK(rig.shell.counter("folderRequests") == 1);

  click_as_shown(harness, rig.row(4));
  CHECK(rig.text("paneStatus") == QStringLiteral("On another computer"));
  CHECK(rig.item("lookInFolder").isVisible());
  REQUIRE(rig.item("openAnyway").isVisible());
  // Everything is inside the window.
  const QQuickItem& open = rig.item("openAnyway");
  CHECK(harness.window().contentItem()->contains(
      open.mapToScene({open.width(), open.height()})));

  // The session's own row says what is lost, and offers nothing.
  click_as_shown(harness, rig.row(0));
  CHECK(rig.text("paneKind") == QStringLiteral("MetOceanViewer 4 session"));
  CHECK(rig.text("message").contains(QStringLiteral("“blue-ish”")));
  CHECK_FALSE(rig.item("lookInFolder").isVisible());

  rig.add().lookInFolder(url_of(rig.dir.path()));
  REQUIRE(drive_until(
      [&] { return rig.shell.state().projectLayers()->count() == 2; }, 30s));
  CHECK(rig.shell.state().projectLayers()->layers()[1].name ==
        QStringLiteral("Copy"));
}

TEST_CASE("Pictures of a session of MetOceanViewer 4",
          "[.][screenshot][add_data]") {
  const auto size = GENERATE(ShellWindow::usual, ShellWindow::narrowest);
  SessionRig rig{size};
  using Theme = mov::app::Appearance::Theme;
  for (const auto& [theme, word] :
       {std::pair{Theme::Light, "light"}, std::pair{Theme::Dark, "dark"}}) {
    rig.shell.state().appearance()->setTheme(theme);
    set_token_input(rig.harness(), "dark", theme == Theme::Dark);
    for (const auto& [row, what] :
         {std::pair{0, "session"}, std::pair{2, "shift"},
          std::pair{3, "missing"}, std::pair{4, "elsewhere"}}) {
      click_as_shown(rig.harness(), rig.row(row));
      const std::string name =
          std::string{"import-"} + what + "-" +
          (size == ShellWindow::narrowest ? "small-" : "") + word + ".png";
      save_frame(rig.harness(), name.c_str());
    }
  }
}

TEST_CASE("Pictures of the Add data dialog on a run",
          "[.][screenshot][add_data]") {
  const auto size = GENERATE(ShellWindow::usual, ShellWindow::narrowest);
  // As it should be; a wrong grid, whose run may be in feet; a doubt.
  const std::string state = GENERATE("", "wrong-", "doubt-");
  DialogRig rig{{levels, currents, gauges}, size};
  click_as_shown(rig.harness(), rig.row(0));
  write_bytes(rig.dir / "east.txt", latitude_first);
  rig.run().chooseStationFile(state == "doubt-" ? url_of(rig.dir / "east.txt")
                                                : fixture_url(stations));
  rig.run().chooseDatum(1);
  rig.run().setStartDate(QStringLiteral("Sep 5, 2004"));
  rig.run().setStartTime(QStringLiteral("00:00"));
  if (state == "wrong-") {
    rig.run().setCrs(QStringLiteral("26916"));
  }
  rig.look("crsNote");
  using Theme = mov::app::Appearance::Theme;
  for (const auto& [theme, word] :
       {std::pair{Theme::Light, "light"}, std::pair{Theme::Dark, "dark"}}) {
    rig.shell.state().appearance()->setTheme(theme);
    set_token_input(rig.harness(), "dark", theme == Theme::Dark);
    const std::string name = "add-data-run-" + state +
                             (size == ShellWindow::narrowest ? "small-" : "") +
                             word + ".png";
    save_frame(rig.harness(), name.c_str());
  }
}

TEST_CASE("Pictures of the calendar of a run's start",
          "[.][screenshot][add_data][calendar]") {
  const auto size = GENERATE(ShellWindow::usual, ShellWindow::narrowest);
  DialogRig rig{{levels}, size};
  QuickHarness& harness = rig.harness();
  rig.run().chooseStationFile(fixture_url(stations));
  rig.run().chooseDatum(1);
  rig.run().setStartDate(QStringLiteral("Sep 5, 2004"));
  rig.look("crsNote");
  tab_to(harness, *item_in(rig.item("startDate"), "calendarButton"));
  harness.press_key(Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
  REQUIRE(wait_until_opened(rig.start_calendar()));
  harness.press_key(Qt::Key_Down);
  using Theme = mov::app::Appearance::Theme;
  for (const auto& [theme, word] :
       {std::pair{Theme::Light, "light"}, std::pair{Theme::Dark, "dark"}}) {
    rig.shell.state().appearance()->setTheme(theme);
    set_token_input(harness, "dark", theme == Theme::Dark);
    const std::string name = std::string{"start-calendar-"} +
                             (size == ShellWindow::narrowest ? "small-" : "") +
                             word + ".png";
    save_frame(harness, name.c_str());
  }
}

TEST_CASE("Pictures of the Add data dialog", "[.][screenshot][add_data]") {
  const auto size = GENERATE(ShellWindow::usual, ShellWindow::narrowest);
  DialogRig rig{{marks, more_marks, gauges, broken}, size};
  using Theme = mov::app::Appearance::Theme;
  for (const auto& [theme, word] :
       {std::pair{Theme::Light, "light"}, std::pair{Theme::Dark, "dark"}}) {
    rig.shell.state().appearance()->setTheme(theme);
    set_token_input(rig.harness(), "dark", theme == Theme::Dark);
    const std::string name = std::string{"add-data-marks-"} +
                             (size == ShellWindow::narrowest ? "small-" : "") +
                             word + ".png";
    save_frame(rig.harness(), name.c_str());
    // With its classes.
    rig.item("hwmMore").setProperty("checked", true);
    save_frame(rig.harness(), ("more-" + name).c_str());
    rig.item("hwmMore").setProperty("checked", false);
  }
}
