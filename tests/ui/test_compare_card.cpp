// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Details card in Compare mode, in the Shell (DetailsFrame.qml,
// CompareBar.qml, CompareContent.qml; docs/chart-design.md §7.3): the way in
// and out, the list by hand and by keyboard, Remove all and its Undo, the
// selected station's row, the chart, and what a screen reader hears. The words
// are app's (test_compare_panel.cpp, test_compare_words.cpp); the letters and
// the highlighted line are the chart's (test_chart_compare.cpp).

#include <QAccessible>
#include <QDateTime>
#include <QImage>
#include <QKeySequence>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <Qt>
#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <chrono>
#include <string>
#include <string_view>
#include <vector>

#include "../app/catalog_test_support.hpp"
#include "../app/project_layer_fixtures.hpp"
#include "control_checklist.hpp"
#include "held_key.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_color.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/details.hpp"
#include "mov/app/export.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/station_ref.hpp"
#include "shell_rig.hpp"
#include "station_rig.hpp"

namespace {

using mov::app::ComparePanel;
using mov::core::provider::Coops;
using mov::test::Announcements;
using mov::test::item_in;
using mov::test::item_named;
using mov::test::providers::HttpRequest;
using namespace std::chrono_literals;

/// Seven gauges, A to G by name, with observations and predictions.
constexpr std::string_view gauges =
    R"({"id":"8000001","name":"Alder","lon":-87.2,"lat":30.4,"coops":{"observed":["six_minute"],"predictions":"any_interval","datums_offered":["MLLW"]}},
{"id":"8000002","name":"Birch","lon":-87.4,"lat":30.4,"coops":{"observed":["six_minute"],"predictions":"any_interval","datums_offered":["MLLW"]}},
{"id":"8000003","name":"Cedar","lon":-87.6,"lat":30.4,"coops":{"observed":["six_minute"],"predictions":"any_interval","datums_offered":["MLLW"]}},
{"id":"8000004","name":"Dogwood","lon":-87.8,"lat":30.4,"coops":{"observed":["six_minute"],"predictions":"any_interval","datums_offered":["MLLW"]}},
{"id":"8000005","name":"Elm","lon":-88.0,"lat":30.4,"coops":{"observed":["six_minute"],"predictions":"any_interval","datums_offered":["MLLW"]}},
{"id":"8000006","name":"Fir","lon":-88.2,"lat":30.4,"coops":{"observed":["six_minute"],"predictions":"any_interval","datums_offered":["MLLW"]}},
{"id":"8000007","name":"Ginkgo","lon":-88.4,"lat":30.4,"coops":{"observed":["six_minute"],"predictions":"any_interval","datums_offered":["MLLW"]}})";

[[nodiscard]] mov::view::StationRef gauge(int n) {
  const auto id =
      mov::core::StationId<Coops>::make("800000" + std::to_string(n));
  REQUIRE(id.has_value());
  return mov::view::CatalogRef<Coops>{.id = *id};
}

/// Everybody answers but Cedar, which is refused, and Dogwood, which never
/// does.
[[nodiscard]] mov::test::providers::FakeResponse answers(const HttpRequest& r) {
  const QString url = r.url.toString();
  if (url.contains(QStringLiteral("8000003"))) {
    return mov::test::providers::json("no", 403);
  }
  if (url.contains(QStringLiteral("8000004"))) {
    return mov::test::providers::hang(r);
  }
  return mov::test::providers::answer(r);
}

struct Rig {
  explicit Rig(mov::test::ShellAnswers script = mov::test::providers::answer,
               mov::test::ShellWindow size = mov::test::ShellWindow::usual)
      : shell{dir.path(), size, std::move(script)} {
    shell.state().stationLayers()->install<Coops>(
        mov::test::four_coops_layer(gauges));
  }

  [[nodiscard]] mov::app::AppState& state() { return shell.state(); }
  [[nodiscard]] mov::test::QuickHarness& harness() { return shell.harness; }
  [[nodiscard]] ComparePanel& panel() { return *state().comparePanel(); }
  [[nodiscard]] QQuickItem& item(const char* name) {
    return *item_named(harness(), name);
  }
  /// The set's Range field: the Query's has the same name.
  [[nodiscard]] QQuickItem& range() {
    return *item_in(item("compareBar"), "rangeField");
  }
  [[nodiscard]] QQuickItem& row(int index) {
    const std::string name = "compareRow" + std::to_string(index);
    return item(name.c_str());
  }
  [[nodiscard]] bool shows(const char* name) {
    const QQuickItem* const found = harness().find(QString::fromLatin1(name));
    return found != nullptr and found->isVisible();
  }
  /// The station's name in the header.
  [[nodiscard]] std::string station() {
    return text_in("stationHeading", "cardTitle");
  }
  /// The text of `name` in `parent`.
  [[nodiscard]] std::string text_in(const char* parent, const char* name) {
    return item_in(item(parent), name)
        ->property("text")
        .toString()
        .toStdString();
  }
  [[nodiscard]] std::string text(const char* name) {
    return item(name).property("text").toString().toStdString();
  }

  /// A file's station, whose values are of one day in 2015.
  void add_storm() {
    state().compare().set().add(mov::view::ProjectStationRef{
        .layer = mov::test::app::add_project(*state().projectLayers(),
                                             "io/imeds/msl_small.imeds",
                                             QStringLiteral("run.imeds")),
        .station = 0});
  }
  void add(const std::vector<int>& stations) {
    for (const int n : stations) {
      state().compare().set().add(gauge(n));
    }
  }
  /// In Compare mode with `stations`, each with its data or without.
  void compare(const std::vector<int>& stations) {
    add(stations);
    panel().setComparing(true);
    REQUIRE(mov::test::drive_until(
        [&] {
          return std::ranges::none_of(
              state().compare().set().members(), [&](const auto& m) {
                return m and state().compare().data().takes_cancel(m->id) and
                       mov::view::station_of(m->choice) != gauge(4);
              });
        },
        30s));
    settle();
  }
  /// Waits until the card is laid out, or closed; not at all when it is.
  void settle() {
    REQUIRE(mov::test::drive_until(
        [&] {
          const auto* const frame = harness().find("detailsFrame");
          return frame != nullptr and
                 (not frame->isVisible() or frame->height() > 0);
        },
        5s));
  }
  /// Places every item now: a layout does so only as the next frame is made.
  void lay_out() { REQUIRE(not harness().window().grabWindow().isNull()); }
  void press(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    harness().press_key(key, modifiers);
  }
  [[nodiscard]] std::string focused() {
    return mov::test::focused_name(harness()).toStdString();
  }
  /// Whether A, which must be there, is shown.
  [[nodiscard]] bool first_shown() {
    return mov::test::must(state().compare().set().members()[0]).shown;
  }
  /// The letters of the rows, "ACD".
  [[nodiscard]] std::string letters() {
    std::string out;
    for (int i = 0; i < panel().count(); ++i) {
      out += panel()
                 .data(panel().index(i), ComparePanel::ColorRole)
                 .value<mov::app::ChartColor>()
                 .letter()
                 .toStdString();
    }
    return out;
  }

  mov::test::ScratchDir dir;
  mov::test::ShellRig shell;
};

[[nodiscard]] std::string text_of(const QQuickItem& label) {
  return label.property("text").toString().toStdString();
}

/// The first row has the focus, brought there by the keyboard. (Tab reaches
/// the current row, the one that joined last.)
void focus_list(Rig& rig) {
  const QQuickItem& list = rig.item("compareMembers");
  for (int tabs = 0; tabs < 40 and not list.hasActiveFocus(); ++tabs) {
    mov::test::tab(rig.harness());
  }
  rig.press(Qt::Key_Home);
  REQUIRE(rig.row(0).hasActiveFocus());
}

}  // namespace

// ---- In and out ----

TEST_CASE("the header's Compare button shows the compared stations and back",
          "[ui][compare_card]") {
  Rig rig;
  rig.state().selection()->select(gauge(1));
  QQuickItem& button = rig.item("compareButton");
  CHECK_FALSE(item_in(button, "badge")->isVisible());
  rig.add({2});
  CHECK(item_in(button, "badge")->isVisible());
  CHECK(mov::test::accessible_description(button) ==
        QStringLiteral("1 compared"));
  CHECK(rig.station() == "Alder");
  CHECK(rig.shows("queryBar"));

  rig.harness().click(button);
  CHECK(rig.panel().comparing());
  CHECK(rig.text_in("compareHeading", "cardOverline") ==
        "Compare · 1 of 6 stations");
  CHECK(rig.text("compareNames") == "Birch");
  CHECK(rig.shows("compareBar"));
  CHECK(rig.shows("compareContent"));
  CHECK_FALSE(rig.shows("queryBar"));
  CHECK_FALSE(rig.shows("detailsPanel"));
  CHECK_FALSE(rig.shows("favoriteButton"));
  CHECK_FALSE(rig.shows("stationHeading"));
  // Neither has a chart yet.
  CHECK_FALSE(rig.item("expandButton").isEnabled());

  rig.harness().click(button);
  CHECK_FALSE(rig.panel().comparing());
  CHECK(rig.shows("detailsPanel"));
  CHECK(rig.station() == "Alder");
}

TEST_CASE("the card stays open without a selection while it compares",
          "[ui][compare_card]") {
  Rig rig;
  rig.state().selection()->select(gauge(1));
  rig.compare({1});
  rig.state().selection()->clear();
  CHECK(rig.shows("detailsFrame"));
  mov::test::tab_to(rig.harness(), rig.item("detailsCloseButton"));
  CHECK(rig.focused() == "Close compare");
  rig.press(Qt::Key_Space);
  CHECK_FALSE(rig.shows("detailsFrame"));
  CHECK_FALSE(rig.panel().comparing());
  CHECK(rig.letters() == "A");
  CHECK(rig.item("fallback").hasActiveFocus());
}

TEST_CASE("six buttons leave a long station name its room",
          "[ui][compare_card]") {
  Rig rig;
  rig.state().selection()->select(gauge(1));
  CHECK(item_in(rig.item("stationHeading"), "cardTitle")->width() >= 212.0);
}

// ---- The list ----

TEST_CASE("the list is one tab stop, with a key for all a row does",
          "[ui][compare_card]") {
  Rig rig;
  rig.compare({1, 2, 5});
  focus_list(rig);
  CHECK(rig.focused().starts_with("A, Alder, NOAA CO-OPS"));
  CHECK(mov::test::focus_ring_shown(
      *item_in(rig.row(0), "compareRowBackground")));
  rig.press(Qt::Key_Up);
  CHECK(rig.row(0).hasActiveFocus());
  rig.press(Qt::Key_Down);
  CHECK(rig.focused().starts_with("B, Birch"));
  rig.press(Qt::Key_End);
  CHECK(rig.focused().starts_with("C, Elm"));
  rig.press(Qt::Key_Home);

  SECTION("Space hides the line and shows it again") {
    rig.press(Qt::Key_Space);
    CHECK(rig.focused().ends_with("hidden"));
    CHECK_FALSE(rig.first_shown());
    rig.press(Qt::Key_Space);
    CHECK(rig.focused().ends_with("shown"));
  }
  SECTION("Enter highlights, and again does not") {
    rig.press(Qt::Key_Return);
    CHECK(rig.focused().ends_with("highlighted"));
    CHECK(rig.row(0).property("highlighted").toBool());
    rig.press(Qt::Key_Return);
    CHECK_FALSE(rig.row(0).property("highlighted").toBool());
  }
  SECTION("Delete takes the station out, and the next row is current") {
    rig.press(Qt::Key_Delete);
    CHECK(rig.letters() == "BC");
    CHECK(rig.focused().starts_with("B, Birch"));
    rig.press(Qt::Key_Down);
    rig.press(Qt::Key_Delete);
    CHECK(rig.letters() == "B");
    CHECK(rig.focused().starts_with("B, Birch"));
    // With no row left, back to the bar.
    rig.press(Qt::Key_Delete);
    CHECK(rig.letters().empty());
    CHECK(rig.range().hasActiveFocus());
  }
  SECTION("Backspace takes it out too") {
    rig.press(Qt::Key_Backspace);
    CHECK(rig.letters() == "BC");
  }
  SECTION("Tab leaves it at once") {
    mov::test::tab(rig.harness());
    CHECK_FALSE(rig.focused().starts_with("B"));
    CHECK_FALSE(rig.item("compareMembers").hasActiveFocus());
    mov::test::backtab(rig.harness());
    CHECK(rig.row(0).hasActiveFocus());
    mov::test::backtab(rig.harness());
    CHECK(rig.range().hasActiveFocus());
  }
}

TEST_CASE("Ctrl Enter and a double click open the station's Details",
          "[ui][compare_card]") {
  Rig rig;
  rig.compare({1, 2});
  SECTION("by keyboard: the focus goes to the button that leads back") {
    focus_list(rig);
    rig.press(Qt::Key_Down);
    rig.press(Qt::Key_Return, Qt::ControlModifier);
    CHECK(rig.item("compareButton").hasActiveFocus());
  }
  SECTION("by hand, which leaves the highlight as it was") {
    const bool other = GENERATE(false, true);
    if (other) {
      rig.panel().toggleHighlight(0);
    }
    const auto before = rig.state().compare().set().highlighted();
    rig.harness().double_click(rig.row(1));
    CHECK(rig.state().compare().set().highlighted() == before);
  }
  CHECK_FALSE(rig.panel().comparing());
  CHECK(rig.state().selection()->station() == gauge(2));
  CHECK(rig.station() == "Birch");
}

TEST_CASE("a click highlights the row, and shows no ring",
          "[ui][compare_card]") {
  Rig rig;
  rig.compare({1, 2});
  rig.harness().click(rig.row(1));
  CHECK(rig.row(1).property("highlighted").toBool());
  CHECK(rig.row(1).hasActiveFocus());
  CHECK_FALSE(mov::test::focus_ring_shown(
      *item_in(rig.row(1), "compareRowBackground")));
}

TEST_CASE("a screen reader can show and highlight a row",
          "[ui][compare_card]") {
  Rig rig;
  rig.compare({1, 2});
  QAccessibleInterface* const node =
      QAccessible::queryAccessibleInterface(&rig.row(0));
  REQUIRE(node != nullptr);
  QAccessibleActionInterface* const actions = node->actionInterface();
  REQUIRE(actions != nullptr);
  actions->doAction(QAccessibleActionInterface::toggleAction());
  CHECK_FALSE(rig.first_shown());
  actions->doAction(QAccessibleActionInterface::pressAction());
  CHECK(rig.row(0).property("highlighted").toBool());
  // The keys, which the row does not say.
  const QString keys =
      mov::test::accessible_description(rig.item("compareMembers"));
  for (const char* const key : {"Space", "Enter", "Delete", "Details"}) {
    CAPTURE(key);
    CHECK(keys.contains(QLatin1String{key}));
  }
}

TEST_CASE("a row's eye and cross work by hand, and take no focus",
          "[ui][compare_card]") {
  Rig rig;
  rig.compare({1, 2});
  const QQuickItem& eye = *item_in(rig.row(0), "compareEye");
  mov::test::check_eye_says_it(eye, true);
  rig.harness().click(eye);
  CHECK_FALSE(rig.first_shown());
  CHECK_FALSE(rig.row(0).property("highlighted").toBool());
  mov::test::check_eye_says_it(eye, false);
  rig.harness().click(*item_in(rig.row(0), "compareRemove"));
  CHECK(rig.letters() == "B");
  CHECK_FALSE(rig.item("compareMembers").hasActiveFocus());
}

TEST_CASE("Tab goes on to the Retry of the current row, or its Cancel",
          "[ui][compare_card]") {
  Rig rig{answers};
  rig.compare({1, 3, 4});
  CHECK(rig.text("compareLoaded") == "1 of 3 stations loaded");
  CHECK_FALSE(rig.item("compareSaved").isVisible());  // nothing of a session
  focus_list(rig);
  rig.press(Qt::Key_Down);
  CHECK(rig.focused() ==
        "B, Cedar, NOAA CO-OPS turned the request down., shown");
  mov::test::tab(rig.harness());
  CHECK(rig.focused() == "Retry, Cedar");
  // Another row's button is no stop.
  mov::test::tab(rig.harness());
  CHECK(rig.focused() != "Cancel, Dogwood");
  mov::test::backtab(rig.harness());
  CHECK(rig.focused() == "Retry, Cedar");
  mov::test::backtab(rig.harness());
  CHECK(rig.row(1).hasActiveFocus());

  rig.press(Qt::Key_Down);
  CHECK(rig.row(2).hasActiveFocus());
  mov::test::tab(rig.harness());
  CHECK(rig.focused() == "Cancel, Dogwood");
  rig.press(Qt::Key_Space);
  CHECK(rig.focused() == "Retry, Dogwood");
}

TEST_CASE("Of five stations a row keeps one small button and the focus on it",
          "[ui][compare_card]") {
  Rig rig{answers};
  // Dogwood last: the network's next station waits for it.
  rig.compare({1, 2, 5, 3, 4});
  focus_list(rig);
  rig.press(Qt::Key_End);
  mov::test::tab(rig.harness());
  CHECK(rig.focused() == "Cancel, Dogwood");
  for (const char* const name :
       {"Retry, Dogwood", "Cancel, Dogwood", "Retry, Dogwood"}) {
    rig.press(Qt::Key_Space);
    CHECK(rig.focused() == name);
  }
  // The reason alone: the source has no room.
  CHECK(text_of(*item_in(rig.row(4), "compareDetail")) == "Cancelled");
  // Refused again: Cancel, and at last Retry.
  mov::test::backtab(rig.harness());
  rig.press(Qt::Key_Up);
  rig.press(Qt::Key_Right);
  CHECK(rig.focused().starts_with("D, Cedar"));
  mov::test::tab(rig.harness());
  REQUIRE(rig.focused() == "Retry, Cedar");
  // Its reason is cut short in the row.
  CHECK(rig.row(3).property("hint") == "NOAA CO-OPS turned the request down.");
  rig.press(Qt::Key_Space);
  CHECK(rig.focused() == "Cancel, Cedar");
  CHECK(mov::test::drive_until([&] { return rig.focused() == "Retry, Cedar"; },
                               30s));
}

TEST_CASE("A row whose button goes as the columns change has the focus",
          "[ui][compare_card]") {
  Rig rig{answers};
  rig.compare({1, 2, 5, 4});
  focus_list(rig);
  rig.press(Qt::Key_End);
  mov::test::tab(rig.harness());
  REQUIRE(rig.focused() == "Cancel, Dogwood");
  rig.add({6});  // two columns
  CHECK(rig.row(3).hasActiveFocus());
  mov::test::tab(rig.harness());
  REQUIRE(rig.focused() == "Cancel, Dogwood");
  rig.panel().remove(4);  // and one again
  CHECK(rig.row(3).hasActiveFocus());
  CHECK(mov::test::focus_ring_shown(
      *item_in(rig.row(3), "compareRowBackground")));
}

TEST_CASE("Show goes to the days of a file that has none in the range",
          "[ui][compare_card]") {
  Rig rig;
  // Alone it shows all it has, and there is no range to choose.
  rig.add_storm();
  rig.compare({});
  CHECK(rig.shows("compareChart"));
  const QQuickItem& range = rig.range();
  CHECK_FALSE(range.property("available").toBool());
  CHECK(range.property("unavailableReason") ==
        QStringLiteral("The data come from a file"));

  rig.compare({1});
  CHECK(range.property("available").toBool());
  const QQuickItem& row = rig.row(0);
  CHECK(text_of(*item_in(row, "compareDetail"))
            .ends_with("No values in this range"));
  CHECK(text_of(*item_in(row, "compareNote")) == "Its values: Jul 1, 2015");
  const QQuickItem& show = *item_in(row, "compareAction");
  REQUIRE(show.isVisible());
  focus_list(rig);
  mov::test::tab(rig.harness());
  CHECK(show.hasActiveFocus());
  CHECK(rig.focused().ends_with("changes the range of all stations"));
  rig.press(Qt::Key_Space);
  REQUIRE(mov::test::drive_until(
      [&] {
        return rig.panel()
                   .data(rig.panel().index(0), ComparePanel::PeakRole)
                   .toString() != QString{};
      },
      30s));
  CHECK_FALSE(show.isVisible());
  CHECK(row.hasActiveFocus());
}

TEST_CASE("a chip has the focus when its button has done its work",
          "[ui][compare_card]") {
  Rig rig;
  rig.add_storm();
  rig.compare({1, 2, 5, 6});
  focus_list(rig);
  mov::test::tab(rig.harness());
  const QQuickItem& show = *item_in(rig.row(0), "compareSmallAction");
  REQUIRE(show.hasActiveFocus());
  rig.press(Qt::Key_Space);
  REQUIRE(mov::test::drive_until([&] { return not show.isVisible(); }, 30s));
  CHECK(rig.row(0).hasActiveFocus());
  CHECK(mov::test::focus_ring_shown(
      *item_in(rig.row(0), "compareRowBackground")));
}

TEST_CASE("five stations stand in two columns", "[ui][compare_card]") {
  Rig rig;
  rig.compare({1, 2, 5, 6});
  const double wide = rig.row(0).width();
  rig.add({7});
  CHECK(rig.row(0).width() < wide / 2.0);
  CHECK(rig.row(1).y() == rig.row(0).y());
  CHECK(rig.row(2).y() > rig.row(0).y());
  focus_list(rig);
  rig.press(Qt::Key_Down);
  CHECK(rig.focused().starts_with("C, "));
  rig.press(Qt::Key_Right);
  CHECK(rig.focused().starts_with("D, "));
  rig.press(Qt::Key_Down);  // none under it: the last
  CHECK(rig.focused().starts_with("E, "));
  rig.press(Qt::Key_Up);
  rig.press(Qt::Key_Left);  // C is the first of its line: on to B
  CHECK(rig.focused().starts_with("B, "));
  rig.press(Qt::Key_Up);
  CHECK(rig.focused().starts_with("B, "));
}

// ---- Refresh ----

TEST_CASE("Refresh stands before Export in both modes and fetches once",
          "[ui][compare_card][refresh]") {
  std::atomic<bool> late{false};
  std::atomic<int> asked{0};
  Rig rig{[&late, &asked](const HttpRequest& r) {
    asked += static_cast<int>(late);
    return late ? mov::test::providers::hang(r)
                : mov::test::providers::answer(r);
  }};
  const bool comparing = GENERATE(false, true);
  CAPTURE(comparing);
  mov::app::Details& details = *rig.state().details();
  const auto lands = [&] {
    return mov::test::drive_until(
        [&] {
          return details.kind() == mov::app::Details::Kind::Ready and
                 not details.refreshing();
        },
        30s);
  };
  QQuickItem& button = rig.item("refreshButton");
  if (comparing) {
    rig.compare({1, 2});
  } else {
    rig.state().selection()->select(gauge(1));
    CHECK_FALSE(button.property("available").toBool());
    REQUIRE(lands());
    rig.settle();
  }
  const auto refreshing = [&] {
    return comparing ? rig.panel().loadedText().startsWith(u"Refreshing ")
                     : details.refreshing();
  };
  const QString chart = comparing ? QStringLiteral("compareChart")
                                  : QStringLiteral("detailsChart");
  CHECK(mov::test::icon_of(rig.harness(), button, "refresh")->isVisible());
  mov::test::check_target_size(button);
  rig.lay_out();
  CHECK(rig.item("compareButton").mapToScene({}).x() <
        button.mapToScene({}).x());
  CHECK(button.mapToScene({}).x() <
        rig.item("downloadDataButton").mapToScene({}).x());

  late = true;
  SECTION("a double click is one fetch") {
    rig.harness().click(button);
    rig.harness().click(button);
    CHECK(refreshing());
    CHECK(rig.shows(chart.toUtf8().constData()));
    REQUIRE(mov::test::drive_until([&] { return asked > 0; }, 10s));
    // Observed and predicted, for each station.
    CHECK(asked <= (comparing ? 4 : 2));
    CHECK_FALSE(button.property("available").toBool());
    CHECK(mov::test::accessible_description(button) ==
          QStringLiteral("Data are on their way"));
  }
  SECTION("from the keyboard, which stays on it") {
    mov::test::tab_to(rig.harness(), button);
    CHECK(rig.focused() == "Refresh");
    rig.press(Qt::Key_Space);
    CHECK(refreshing());
    CHECK(button.hasActiveFocus());
    rig.press(Qt::Key_Space);  // it says why it does nothing now
    CHECK(refreshing());
  }
  SECTION("by the platform's key") {
    QObject* const command = mov::test::command(rig.shell, "refresh");
    // Which keys, test_shell_commands.cpp has. The shortcut that hears them
    // and the text shown for them are the same.
    const QKeySequence keys{command->property("keys").toString()};
    CHECK_FALSE(keys.isEmpty());
    CHECK(command->property("keysText").toString() ==
          keys.toString(QKeySequence::NativeText));
    CHECK(command->property("enabled").toBool());
    REQUIRE(QMetaObject::invokeMethod(command, "trigger"));
    CHECK(refreshing());
    CHECK_FALSE(command->property("enabled").toBool());
  }
}

TEST_CASE("a row says in full what its newer data wait for",
          "[ui][compare_card][refresh]") {
  bool late = false;
  Rig rig{[&late](const HttpRequest& r) {
    return late ? mov::test::providers::hang(r)
                : mov::test::providers::answer(r);
  }};
  rig.compare({1, 2, 5});
  late = true;
  rig.panel().refresh();
  const auto waits = [&](int row) {
    return rig.panel()
        .data(rig.panel().index(row), ComparePanel::DetailRole)
        .toString()
        .startsWith(u"Waiting for ");
  };
  // Two of a network's requests are under way at once.
  REQUIRE(mov::test::drive_until([&] { return waits(2); }, 10s));
  rig.lay_out();
  const QQuickItem& row = rig.row(2);
  CHECK(item_in(row, "comparePeak")->isVisible());
  const QQuickItem& detail = *item_in(row, "compareDetail");
  CHECK(text_of(detail) == "Waiting for other requests");
  CHECK_FALSE(detail.property("truncated").toBool());
}

TEST_CASE("Refresh says of a file's stations that they are none of a network",
          "[ui][compare_card][refresh]") {
  Rig rig;
  rig.add_storm();
  rig.panel().setComparing(true);
  QQuickItem& button = rig.item("refreshButton");
  REQUIRE(mov::test::drive_until([&] { return rig.panel().hasChart(); }, 30s));
  CHECK(mov::test::accessible_description(button) ==
        QStringLiteral("The data come from a file"));
  rig.harness().click(button);
  CHECK(rig.panel().allLoaded());
}

// ---- Remove all, and Undo ----

TEST_CASE("Remove all is offered from two stations on, before the others",
          "[ui][compare_card]") {
  Rig rig;
  rig.state().selection()->select(gauge(7));
  rig.add({1, 2});
  CHECK_FALSE(rig.shows("compareClearButton"));  // Details has its star
  rig.panel().setComparing(true);
  const QQuickItem& button = rig.item("compareClearButton");
  CHECK(button.isVisible());
  CHECK_FALSE(rig.shows("favoriteButton"));
  CHECK(mov::test::icon_of(rig.harness(), button, "playlist_remove")
            ->isVisible());
  mov::test::check_target_size(button);
  const QQuickItem& compare = rig.item("compareButton");
  rig.lay_out();
  CHECK(button.mapToScene({}).x() < compare.mapToScene({}).x());
  mov::test::tab_to(rig.harness(), button);
  CHECK(rig.focused() == "Remove all 2 stations from compare");
  CHECK(mov::test::focus_ring_shown(button));
  mov::test::tab(rig.harness());
  CHECK(compare.hasActiveFocus());
  rig.add({5});
  CHECK(button.property("text").toString() ==
        QStringLiteral("Remove all 3 stations from compare"));

  // The others stand where they did.
  rig.lay_out();
  const double at = compare.mapToScene({}).x();
  rig.panel().remove(0);
  rig.panel().remove(0);
  CHECK_FALSE(button.isVisible());
  rig.lay_out();
  CHECK(compare.mapToScene({}).x() == at);
}

TEST_CASE("Remove all empties the card at once, and Undo fills it again",
          "[ui][compare_card]") {
  Rig rig;
  rig.compare({1, 2, 5});
  rig.panel().setShown(1, false);
  CHECK_FALSE(rig.shows("compareCleared"));
  const Announcements announcements;
  const bool by_keyboard = GENERATE(false, true);
  CAPTURE(by_keyboard);
  const auto press_it = [&](const char* name) {
    if (by_keyboard) {
      mov::test::tab_to(rig.harness(), rig.item(name));
      rig.press(Qt::Key_Space);
    } else {
      rig.harness().click(rig.item(name));
    }
  };

  press_it("compareClearButton");
  CHECK(rig.panel().count() == 0);
  CHECK(rig.shows("detailsFrame"));
  CHECK_FALSE(rig.shows("compareClearButton"));
  CHECK_FALSE(rig.shows("compareMembers"));
  CHECK_FALSE(rig.shows("compareChart"));
  CHECK(rig.text_in("compareHeading", "cardOverline") ==
        "Compare · 0 of 6 stations");
  CHECK(rig.text_in("compareHeading", "cardTitle") == "Compare stations");
  CHECK(rig.text("compareClearedText") == "3 stations removed from compare");
  CHECK(rig.shows("compareHint"));
  CHECK_FALSE(rig.range().property("available").toBool());
  const QQuickItem& undo = rig.item("compareUndoClear");
  CHECK(undo.hasActiveFocus());
  CHECK(mov::test::focus_ring_shown(undo) == by_keyboard);
  CHECK(rig.focused() == "Undo, bring back 3 stations");
  // It stands over the hint, at the card's right.
  rig.lay_out();
  const QQuickItem& hint = rig.item("compareHint");
  CHECK(undo.mapToScene({}).y() < hint.mapToScene({}).y());
  CHECK(undo.mapToScene(QPointF{undo.width(), 0}).x() ==
        hint.mapToScene(QPointF{hint.width(), 0}).x());

  press_it("compareUndoClear");
  CHECK(rig.letters() == "ABC");
  CHECK_FALSE(rig.shows("compareCleared"));
  CHECK_FALSE(rig.shows("compareHint"));
  CHECK(rig.shows("compareClearButton"));
  CHECK_FALSE(mov::test::must(rig.state().compare().set().members()[1]).shown);
  const QQuickItem& last = rig.row(2);
  CHECK(last.hasActiveFocus());
  CHECK(mov::test::focus_ring_shown(*item_in(last, "compareRowBackground")) ==
        by_keyboard);

  REQUIRE(announcements.heard().size() == 2);
  CHECK(announcements.heard()[0].message ==
        QStringLiteral("3 stations removed from compare"));
  CHECK(announcements.heard()[1].message ==
        QStringLiteral("3 stations back in compare"));
}

TEST_CASE("a key held on Remove all does not run into Undo",
          "[ui][compare_card]") {
  Rig rig;
  rig.compare({1, 2});
  const auto repeat = GENERATE(from_range(mov::test::key_repeats));
  const auto key = GENERATE(from_range(mov::test::activation_keys));
  CAPTURE(key.name);
  mov::test::tab_to(rig.harness(), rig.item("compareClearButton"));
  mov::test::hold(rig.harness(), key, repeat);
  CHECK(rig.panel().count() == 0);
  CHECK(rig.item("compareUndoClear").hasActiveFocus());
}

TEST_CASE("the tooltip of Remove all goes with its button",
          "[ui][compare_card]") {
  Rig rig;
  rig.compare({1, 2});
  const QQuickItem& button = rig.item("compareClearButton");
  const QObjectList& children = button.children();
  const auto found = std::ranges::find_if(children, [](const QObject* child) {
    return child->inherits("QQuickToolTip");
  });
  REQUIRE(found != children.end());
  const QObject& tool_tip = **found;
  rig.harness().hover(button);
  REQUIRE(mov::test::wait_until_opened(tool_tip));
  rig.harness().click(button);
  CHECK(mov::test::wait_until_closed(tool_tip));
  // Nor is it back before the pointer is.
  rig.panel().undoClear();
  CHECK_FALSE(tool_tip.property("visible").toBool());
}

TEST_CASE("the selected station is offered under a cleared comparison",
          "[ui][compare_card]") {
  Rig rig;
  rig.state().selection()->select(gauge(1));
  rig.compare({1, 2});
  CHECK_FALSE(rig.shows("compareCandidate"));
  rig.harness().click(rig.item("compareClearButton"));
  CHECK(rig.shows("compareCandidate"));
  CHECK(rig.text("candidateName") == "Alder");
  rig.lay_out();
  CHECK(rig.item("compareCandidate").mapToScene({}).y() >
        rig.item("compareHint").mapToScene({}).y());
  // Adding it ends the offer.
  rig.harness().click(rig.item("candidateAdd"));
  CHECK(rig.letters() == "A");
  CHECK_FALSE(rig.shows("compareCleared"));
}

TEST_CASE("Undo is still there when the card is opened again",
          "[ui][compare_card]") {
  Rig rig;
  rig.compare({1, 2});
  rig.harness().click(rig.item("compareClearButton"));
  rig.harness().click(rig.item("detailsCloseButton"));
  CHECK_FALSE(rig.shows("detailsFrame"));
  rig.state().selection()->select(gauge(5));
  rig.panel().setComparing(true);
  rig.settle();
  CHECK(rig.shows("compareCleared"));
  rig.harness().click(rig.item("compareUndoClear"));
  CHECK(rig.letters() == "AB");
}

// ---- The selected station ----

TEST_CASE("the selected station is added from its row, which had the focus",
          "[ui][compare_card]") {
  Rig rig;
  rig.state().selection()->select(gauge(1));
  rig.panel().setComparing(true);
  CHECK(rig.shows("compareHint"));
  CHECK(rig.text("candidateName") == "Alder");
  mov::test::tab_to(rig.harness(), rig.item("candidateAdd"));
  CHECK(rig.focused() == "Add Alder to compare");
  const Announcements announcements;
  rig.press(Qt::Key_Space);
  CHECK(rig.letters() == "A");
  CHECK_FALSE(rig.shows("compareCandidate"));
  CHECK_FALSE(rig.shows("compareHint"));
  CHECK(rig.row(0).hasActiveFocus());
  REQUIRE(announcements.heard().size() == 1);
  CHECK(announcements.heard()[0].message ==
        QStringLiteral("Alder added to compare as A"));

  // Another one's Details button ends the mode.
  rig.state().selection()->select(gauge(2));
  rig.harness().click(rig.item("candidateDetails"));
  CHECK_FALSE(rig.panel().comparing());
  CHECK(rig.station() == "Birch");
}

TEST_CASE("the Compare button has the focus when the candidate goes with it",
          "[ui][compare_card]") {
  Rig rig;
  rig.state().selection()->select(gauge(1));
  rig.panel().setComparing(true);
  mov::test::tab_to(rig.harness(), rig.item("candidateAdd"));
  rig.state().selection()->clear();
  const QQuickItem& button = rig.item("compareButton");
  CHECK(mov::test::drive_until([&] { return button.hasActiveFocus(); }, 5s));
  CHECK(mov::test::focus_ring_shown(button));
}

TEST_CASE("without a station the card says how to add one, by keyboard too",
          "[ui][compare_card]") {
  Rig rig;
  rig.panel().setComparing(true);
  CHECK(rig.text("compareHint").contains("Shift"));
  CHECK(rig.text("compareHint").contains("search"));
}

TEST_CASE("a full set says why the next station has no Add",
          "[ui][compare_card]") {
  Rig rig;
  rig.compare({1, 2, 3, 4, 5, 6});
  const Announcements announcements;
  rig.state().selection()->select(gauge(7));
  CHECK_FALSE(rig.item("candidateAdd").isEnabled());
  CHECK(rig.text("candidateNote") ==
        "Compare holds 6 stations. Remove one to add this one.");
  REQUIRE(announcements.heard().size() == 1);
  CHECK(announcements.heard()[0].message ==
        QStringLiteral("Ginkgo. Compare holds 6 stations. Remove one to add "
                       "this one."));
  rig.panel().remove(0);
  CHECK(rig.item("candidateAdd").isEnabled());
  CHECK_FALSE(rig.shows("candidateNote"));
}

// ---- The bar and the chart ----

TEST_CASE("the measure is chosen in the bar", "[ui][compare_card]") {
  Rig rig;
  rig.compare({1, 2});
  CHECK(rig.text_in("compareHeading", "cardTitle") == "Water level");
  CHECK(rig.text("compareChartTitle") == "Observed");
  CHECK(rig.text("compareUnits") == "m above MLLW");
  CHECK(rig.shows("compareChart"));
  mov::test::tab_to(rig.harness(),
                    *mov::test::container_item(rig.item("measureControl"), 0));
  rig.press(Qt::Key_Right);
  CHECK(rig.panel().measureIndex() == 1);
  CHECK(rig.text("compareChartTitle") == "Predicted");
}

TEST_CASE("with a run in the project the measure is chosen in a menu",
          "[ui][compare_card]") {
  Rig rig;
  rig.compare({1, 2});
  CHECK_FALSE(rig.shows("measureMenu"));
  mov::app::ProjectLayerListModel& projects = *rig.state().projectLayers();
  static_cast<void>(
      mov::test::app::add_table(projects, mov::test::app::run_of_five_days(),
                                QStringLiteral("Fine mesh")));
  projects.setModel(0, true);
  CHECK(rig.shows("measureMenu"));
  CHECK_FALSE(rig.shows("measureControl"));
  CHECK(rig.item("measureMenu").property("text").toString() ==
        QStringLiteral("Observed"));

  rig.item("measureMenu").forceActiveFocus(Qt::TabFocusReason);
  rig.press(Qt::Key_Space);
  auto* const popup = item_named(rig.harness(), "measureMenu")
                          ->findChild<QObject*>("menuFieldPopup");
  REQUIRE(popup != nullptr);
  REQUIRE(mov::test::wait_until_opened(*popup));
  for (int i = 0; i < 3; ++i) {
    rig.press(Qt::Key_Down);
  }
  rig.press(Qt::Key_Return);
  REQUIRE(mov::test::wait_until_closed(*popup));
  CHECK(rig.panel().measureIndex() == 3);
  CHECK(rig.item("measureMenu").property("text").toString() ==
        QStringLiteral("Model · Fine mesh"));

  projects.remove(0);
  CHECK(rig.shows("measureControl"));
  CHECK_FALSE(rig.shows("measureMenu"));
  CHECK(rig.panel().measureIndex() == 0);
}

TEST_CASE("a row shows its peak against the highlighted station's",
          "[ui][compare_card]") {
  Rig rig;
  rig.compare({1, 2});
  const auto against = [&rig](int row) {
    return item_in(rig.row(row), "compareAgainst");
  };
  CHECK_FALSE(against(0)->isVisible());
  rig.panel().toggleHighlight(0);
  CHECK_FALSE(against(0)->isVisible());
  CHECK(against(1)->isVisible());
  // Both answers stop at their highest value, long before the range does.
  CHECK(text_of(*against(1)) == "a gap may hide the peak, here or at A");
}

TEST_CASE("the bar says that a range goes past the stations' data",
          "[ui][compare_card]") {
  Rig rig;
  rig.state().compare().set().add(
      mov::test::app::ref<mov::test::app::Ndbc>("42001"));
  rig.compare({});
  CHECK_FALSE(rig.shows("compareRangeNote"));
  const auto now = QDateTime::currentMSecsSinceEpoch();
  constexpr qint64 day = 86'400'000;
  // The calendar offers no such day: a range from before the zone changed.
  rig.state().compare().data().set_range(mov::core::Between{
      .range = mov::core::TimeRange::make(
                   mov::core::Time{std::chrono::milliseconds{now - day}},
                   mov::core::Time{std::chrono::milliseconds{now + 2 * day}})
                   .value()});
  CHECK(rig.shows("compareRangeNote"));
  CHECK(rig.text("compareRangeNote") == "No data after today");
}

TEST_CASE("All time zones of the compared units asks for the settings",
          "[ui][compare_card]") {
  Rig rig;
  rig.compare({1});
  rig.harness().click(rig.item("compareUnits"));
  rig.harness().click(rig.item("unitsAllZones"));
  CHECK(mov::test::drive_until(
      [&] {
        return mov::test::is_open(
            *mov::test::popup_named(rig.harness(), "settingsDialog"));
      },
      5s));
}

TEST_CASE("In the smallest window the card scrolls to its foot, from the chart",
          "[ui][compare_card]") {
  Rig rig{mov::test::providers::answer, mov::test::ShellWindow::narrowest};
  rig.compare({1, 2, 5, 6});
  QQuickItem& chart = rig.item("compareChart");
  QQuickItem* scroller = &chart;
  while (scroller != nullptr and not scroller->inherits("QQuickFlickable")) {
    scroller = scroller->parentItem();
  }
  REQUIRE(scroller != nullptr);
  REQUIRE(mov::test::drive_until(
      [&] { return scroller->property("interactive").toBool(); }, 5s));
  const auto seen = [scroller](const QQuickItem& item) {
    return scroller->boundingRect().contains(item.mapRectToItem(
        scroller, QRectF{0, 0, item.width(), item.height()}));
  };
  const QQuickItem& foot = rig.item("compareLoaded");
  CHECK_FALSE(seen(foot));
  // The wheel over what shows of the chart is the card's.
  const QPointF at = chart.mapToScene(QPointF{chart.width() / 2, 12});
  REQUIRE(seen(rig.item("compareChartTitle")));
  rig.harness().pointer().wheel(at, -120 * 10);
  CHECK(mov::test::drive_until([&] { return seen(foot); }, 5s));
}

TEST_CASE("Stations added in Station mode make no chart behind it",
          "[ui][compare_card]") {
  Rig rig;
  rig.state().selection()->select(gauge(2));
  rig.compare({1});
  CHECK(rig.shows("compareChart"));
  rig.panel().setComparing(false);
  CHECK(rig.panel().hasChart());
  CHECK(mov::test::drive_until(
      [&] {
        return rig.harness().find(QStringLiteral("compareChart")) == nullptr;
      },
      5s));
  rig.panel().setComparing(true);
  CHECK(rig.shows("compareChart"));
}

TEST_CASE("without a line the chart's place says why", "[ui][compare_card]") {
  Rig rig{answers};
  rig.add({4});
  rig.panel().setComparing(true);
  CHECK(rig.shows("compareNoChart"));
  CHECK_FALSE(rig.shows("compareChart"));
  // The next of the network waits for it.
  rig.panel().cancel(0);
  rig.compare({1});
  CHECK_FALSE(rig.shows("compareNoChart"));
  CHECK(rig.shows("compareChart"));
}

// ---- Search ----

TEST_CASE("Shift Enter in the search compares a station, and goes on",
          "[ui][compare_card]") {
  Rig rig;
  QQuickItem& field = rig.item("searchField");
  field.forceActiveFocus(Qt::TabFocusReason);
  REQUIRE(field.setProperty("text", QStringLiteral("alder")));
  rig.press(Qt::Key_Return, Qt::ShiftModifier);
  CHECK(rig.letters() == "A");
  CHECK_FALSE(rig.state().selection()->active());
  CHECK(field.hasActiveFocus());
  CHECK(rig.shows("searchPanel"));
}

TEST_CASE("Shift Enter held down adds one station, and says it once",
          "[ui][compare_card]") {
  Rig rig;
  QQuickItem& field = rig.item("searchField");
  field.forceActiveFocus(Qt::TabFocusReason);
  REQUIRE(field.setProperty("text", QStringLiteral("alder")));
  const Announcements announcements;
  rig.harness().hold_key(Qt::Key_Return, Qt::ShiftModifier, {}, 3);
  CHECK(rig.letters() == "A");
  CHECK(announcements.heard().size() == 1);
}

TEST_CASE("a second station refused is heard too", "[ui][compare_card]") {
  Rig rig;
  rig.add({1, 2, 3, 4, 5, 6});
  const Announcements announcements;
  rig.add({7});
  rig.add({7});
  CHECK(announcements.heard().size() == 2);
}

// ---- Over the window, and into a file ----

TEST_CASE("the comparison's chart opens over the window",
          "[ui][compare_card][expanded_chart]") {
  Rig rig;
  rig.state().selection()->select(gauge(5));
  rig.compare({1, 2});
  const QObject& dialog =
      *mov::test::popup_named(rig.harness(), "expandedChart");
  SECTION("by the button") {
    REQUIRE(rig.item("expandButton").isEnabled());
    rig.harness().click(rig.item("expandButton"));
  }
  SECTION("by Enter on the chart") {
    mov::test::tab_to(rig.harness(), rig.item("compareChart"));
    rig.press(Qt::Key_Return);
  }
  REQUIRE(mov::test::wait_until_opened(dialog));
  CHECK(dialog.property("comparing").toBool());
  CHECK(dialog.property("chart").value<mov::app::Chart*>() ==
        rig.panel().chart());
  CHECK(dialog.property("title").toString().startsWith(rig.panel().title()));
  CHECK(rig.shows("layoutControl"));
  CHECK(rig.item("compareChart").property("paused").toBool());

  // Its Export is of the comparison.
  rig.harness().click(rig.item("expandedExportButton"));
  const QObject& exporting =
      *mov::test::popup_named(rig.harness(), "exportDialog");
  REQUIRE(mov::test::wait_until_opened(exporting));
  CHECK(exporting.property("scope").toInt() ==
        static_cast<int>(mov::app::Export::Scope::Compare));
}

TEST_CASE("Expand follows the chart that the card shows",
          "[ui][compare_card][expanded_chart]") {
  Rig rig;
  rig.state().selection()->select(gauge(5));
  REQUIRE(mov::test::drive_until(
      [&] { return rig.state().details()->has_chart(); }, 30s));
  CHECK(rig.item("expandButton").isEnabled());
  // Compare without a member has no chart, and Details' is not in the card.
  // Its data can still be exported.
  rig.panel().setComparing(true);
  CHECK_FALSE(rig.item("expandButton").isEnabled());
  CHECK(rig.item("downloadDataButton").isEnabled());
  rig.compare({1});
  CHECK(rig.item("expandButton").isEnabled());
}
