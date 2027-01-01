// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// "Model comparison" on the screen (src/ui/qml/ComparisonBlock.qml,
// PairPopover.qml, MeasuresDialog.qml, StatisticsSection.qml): the table in the
// place of the tiles, its chips and links, the short form of a low card, the
// list of gauges and the tolerance, "All measures", and the statistics beside
// the expanded chart.

#include <QAccessible>
#include <QAccessibleInterface>
#include <QByteArray>
#include <QMetaObject>
#include <QObject>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <QUrl>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <optional>

#include "../app/comparison_rig.hpp"
#include "control_checklist.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/comparison_card.hpp"
#include "mov/app/comparison_models.hpp"
#include "mov/app/details.hpp"
#include "mov/app/file_saver.hpp"
#include "mov/app/pair_picker.hpp"
#include "mov/app/query.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/units.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"
#include "shell_rig.hpp"
#include "station_rig.hpp"

namespace {

using mov::app::ComparisonCard;
using mov::app::RunRowListModel;
using mov::test::item_named;
using mov::test::QuickHarness;
using mov::test::app::add_level;
using mov::test::app::add_run;
using mov::test::app::CardRig;
using mov::test::app::station_of_run;
using namespace std::chrono_literals;

/// The card as the Shell places it, with what it opens. `room` is as high as
/// the card can be.
const QByteArray card_and_dialogs = R"(
import QtQuick
import QtQuick.Layouts
import MetOceanViewer
import MetOceanViewer.Design
Item {
    id: scene
    required property Selection selection
    required property Details details
    required property DisplaySetting display
    required property ComparisonCard card
    property int exportsAsked: 0
    property real room: 1000
    width: 960
    height: 1000
    DetailsFrame {
        id: frame
        width: Tokens.detailsPanelWidth
        height: Math.min(implicitHeight, scene.room)
        selection: scene.selection
        details: scene.details
        contentFocus: panel.mainItem
        expandOffered: scene.details.hasChart
        DetailsPanel {
            id: panel
            objectName: "detailsPanel"
            Layout.fillWidth: true
            details: scene.details
            display: scene.display
            chartName: shown.chartName
            comparison: scene.card
            roomBelow: scene.room - frame.contentTop - Tokens.space2
            onMeasuresRequested: measures.open()
        }
        StationShown {
            id: shown
            details: scene.details
        }
    }
    StatisticsSection {
        objectName: "statisticsSection"
        x: 600
        width: 240
        card: scene.card
        onMeasuresRequested: measures.open()
    }
    MeasuresDialog {
        id: measures
        card: scene.card
        focusFallback: fallback
        onExportRequested: scene.exportsAsked += 1
    }
    Item {
        id: fallback
    }
}
)";

[[nodiscard]] QVariant object(QObject& of) { return QVariant::fromValue(&of); }

/// A CardRig on the screen.
struct Screen {
  explicit Screen(CardRig& of) : rig{of} {
    static_cast<void>(mov::test::require_loaded(harness.load_source(
        card_and_dialogs, {{QStringLiteral("selection"), object(rig.selection)},
                           {QStringLiteral("details"), object(rig.details)},
                           {QStringLiteral("display"), object(rig.display)},
                           {QStringLiteral("card"), object(rig.card)}})));
    REQUIRE(harness.show());
  }

  /// A frame, which lays out what changed.
  void frame() {
    rig.time.advance(0ms);
    static_cast<void>(harness.window().grabWindow());
  }
  [[nodiscard]] QString text(const char* name) const {
    return item_named(harness, name)->property("text").toString();
  }
  [[nodiscard]] bool shows(const char* name) const {
    const QQuickItem* const item = harness.find(QString::fromLatin1(name));
    return item != nullptr and item->isVisible();
  }
  /// An item's place in the window.
  [[nodiscard]] QRectF place(const char* name) const {
    const QQuickItem* const item = item_named(harness, name);
    return item->mapRectToScene({0.0, 0.0, item->width(), item->height()});
  }

  CardRig& rig;
  QuickHarness harness;
};

}  // namespace

TEST_CASE("The table of the runs stands in the tiles' place",
          "[ui][details][comparison]") {
  CardRig rig;
  static_cast<void>(add_run(rig.projects,
                            mov::test::app::run_of_five_days(2.0, 0.2),
                            QStringLiteral("Coarse mesh")));
  Screen screen{rig};
  rig.select_gauge();
  REQUIRE(rig.has_rows(2));
  screen.frame();

  CHECK_FALSE(screen.shows("detailsStats"));
  REQUIRE(screen.shows("comparisonBlock"));
  CHECK(screen.place("comparisonBlock").bottom() <=
        screen.place("detailsChart").top());
  CHECK(screen.text("pairButton") == rig.card.pairText());
  CHECK(screen.shows("highestValues"));
  CHECK_FALSE(screen.shows("comparisonInfo"));
  CHECK(screen.shows("statisticsRun1"));

  SECTION("a run's row says it all to a screen reader") {
    QAccessibleInterface* const node = QAccessible::queryAccessibleInterface(
        item_named(screen.harness, "comparedRun0"));
    REQUIRE(node != nullptr);
    const RunRowListModel& runs = *rig.card.runs();
    const QString sentence =
        runs.data(runs.index(0), RunRowListModel::SentenceRole).toString();
    CHECK(sentence.startsWith(QStringLiteral("Fine mesh: ")));
    CHECK(node->text(QAccessible::Name) == sentence);
  }
  SECTION("the runs' chips are the table's alone, and hide their lines") {
    CHECK(screen.shows("seriesChip0"));
    CHECK_FALSE(screen.shows("seriesChip3"));
    CHECK_FALSE(screen.shows("seriesChip4"));
    screen.harness.click(*item_named(screen.harness, "runChip1"));
    const mov::app::SeriesListModel& series = *rig.details.series();
    const auto visible = [&series](int row) {
      return series
          .data(series.index(row), mov::app::SeriesListModel::VisibleRole)
          .toBool();
    };
    CHECK_FALSE(visible(4));
    CHECK(visible(3));
    CHECK_FALSE(rig.rows()[1].line_shown);
    // And back, by the same chip.
    screen.harness.click(*item_named(screen.harness, "runChip1"));
    CHECK(visible(4));
  }
  SECTION("nothing is wider than the block") {
    const QRectF block = screen.place("comparisonBlock");
    for (const char* const name : {"pairButton", "allMeasures", "comparedRun0",
                                   "runPeak", "highestValues"}) {
      CAPTURE(name);
      CHECK(screen.place(name).left() >= block.left());
      CHECK(screen.place(name).right() <= block.right());
    }
  }
  SECTION("without a run the tiles are back") {
    rig.projects.remove(1);
    rig.projects.remove(0);
    REQUIRE(rig.until([&rig] { return not rig.card.shown(); }));
    screen.frame();
    CHECK(screen.shows("detailsStats"));
    CHECK_FALSE(screen.shows("comparisonBlock"));
  }
}

TEST_CASE("A low card has the table's short form, over the whole chart",
          "[ui][details][comparison]") {
  CardRig rig;
  static_cast<void>(add_run(rig.projects,
                            mov::test::app::run_of_five_days(2.0, 0.2),
                            QStringLiteral("Coarse mesh")));
  Screen screen{rig};
  rig.select_gauge();
  REQUIRE(rig.has_rows(2));
  screen.frame();
  REQUIRE(screen.shows("highestValues"));

  // Too low by a little for the whole form.
  const double needed = screen.place("detailsChart").bottom();
  screen.harness.root().setProperty("room", needed);
  screen.frame();
  CHECK_FALSE(screen.shows("highestValues"));
  CHECK_FALSE(screen.shows("comparisonNote"));
  CHECK(screen.shows("comparedRun0"));
  CHECK(screen.place("detailsChart").bottom() <= needed);
  const double plots = screen.place("detailsChart").height();
  // What has no room is behind the button.
  REQUIRE(screen.shows("comparisonInfo"));
  CHECK(screen.text("comparisonInfo") == rig.card.details());
  CHECK(rig.card.details().contains(QStringLiteral("Highest observed")));

  // Lower still, the chart gives way too, and is whole.
  const double lower = screen.place("detailsChart").bottom() - 40.0;
  screen.harness.root().setProperty("room", lower);
  screen.frame();
  CHECK(screen.place("detailsChart").height() < plots);
  CHECK(screen.place("detailsChart").bottom() <= lower);

  // Where it would have to be too low to be read, one scrolls to it.
  screen.harness.root().setProperty("room", lower - 200.0);
  screen.frame();
  CHECK(screen.place("detailsChart").height() == plots);

  screen.harness.root().setProperty("room", 1000);
  screen.frame();
  CHECK(screen.shows("highestValues"));
}

TEST_CASE("Details says why no gauge is beside a run",
          "[ui][details][comparison]") {
  CardRig rig;
  Screen screen{rig};
  SECTION("far from any") {
    const mov::view::LayerId far = add_run(
        rig.projects,
        mov::test::app::run_of_five_days(
            0.0, 0.0, {.name = "Bayou", .lat = 30.4144, .lon = -87.2112}),
        QStringLiteral("Far"));
    rig.select(station_of_run(far));
    REQUIRE(rig.until([&rig] { return not rig.card.reason().isEmpty(); }));
    screen.frame();
    CHECK(screen.text("comparisonReason") == rig.card.reason());
    // The run's own tiles stay.
    CHECK(screen.shows("detailsStats"));
    CHECK_FALSE(screen.shows("allMeasures"));
    REQUIRE(screen.shows("comparisonWayOut"));
    CHECK(screen.text("comparisonWayOut") == QStringLiteral("Pair with it"));
    screen.harness.click(*item_named(screen.harness, "comparisonWayOut"));
    // The run that was beside that gauge already is there too.
    REQUIRE(rig.has_rows(2));
    screen.frame();
    CHECK_FALSE(screen.shows("comparisonReason"));
    CHECK_FALSE(screen.shows("detailsStats"));
  }
  SECTION("a run without a stated datum has its reason in its row") {
    static_cast<void>(add_level(rig, std::nullopt, QStringLiteral("Unstated")));
    rig.select_gauge();
    REQUIRE(rig.has_rows(2));
    screen.frame();
    const QQuickItem* const row = item_named(screen.harness, "comparedRun1");
    CHECK(mov::test::item_in(*row, "runReason")->property("text").toString() ==
          rig.rows()[1].reason);
    CHECK(screen.text("runWayOut1") == QStringLiteral("State it…"));
  }
}

TEST_CASE("The pair is changed in the list under its button",
          "[ui][details][comparison]") {
  CardRig rig;
  Screen screen{rig};
  rig.select(station_of_run(rig.run));
  REQUIRE(rig.has_rows(1));
  screen.frame();
  screen.harness.click(*item_named(screen.harness, "pairButton"));
  QObject& popover = *mov::test::popup_named(screen.harness, "pairPopover");
  REQUIRE(mov::test::wait_until_opened(popover));
  screen.frame();
  mov::test::check_in_window(screen.harness, popover);
  const auto part = [&popover](const char* name) {
    return mov::test::item_in(*mov::test::part(popover, "contentItem"), name);
  };
  CHECK(part("pairGauge0")->property("text").toString() ==
        QStringLiteral("Pensacola"));
  CHECK(part("pairGauge0")->property("checked").toBool());
  CHECK(part("pairAgainstTide")->isVisible());
  // One run needs no choice of one.
  CHECK_FALSE(part("pairRun")->isVisible());

  SECTION("none") {
    screen.harness.click(*part("pairGauge1"));
    CHECK_FALSE(rig.card.hasRuns());
    CHECK(rig.card.pairText() == QStringLiteral("Choose a gauge"));
    screen.frame();
    CHECK_FALSE(screen.shows("comparisonWayOut"));
  }
  SECTION("against the predicted tide") {
    screen.harness.click(*part("pairAgainstTide"));
    CHECK(rig.card.pairs()->againstTide());
    CHECK(part("pairAgainstTide")->property("checked").toBool());
  }
  SECTION("another tolerance, by Enter; what is none is not taken") {
    auto* const field =
        part("pairTolerance")->property("field").value<QQuickItem*>();
    REQUIRE(field != nullptr);
    CHECK(field->property("text").toString() == QStringLiteral("100"));
    const auto type = [&](const char* text) {
      field->forceActiveFocus();
      QMetaObject::invokeMethod(field, "selectAll");
      mov::test::type_text(screen.harness, QString::fromLatin1(text));
      screen.harness.press_key(Qt::Key_Return);
    };
    type("2500");
    CHECK(rig.card.pairs()->tolerance() == 2500);
    CHECK(popover.property("visible").toBool());
    for (const char* none : {"0", "1e3", "12.5", "0x10"}) {
      CAPTURE(none);
      type(none);
      CHECK(rig.card.pairs()->tolerance() == 2500);
      CHECK(field->property("text").toString() == QStringLiteral("2500"));
    }
  }
}

TEST_CASE("All measures of the runs", "[ui][details][comparison]") {
  CardRig rig{mov::test::app::answer_every_hour};
  const mov::view::LayerId late = add_run(
      rig.projects, mov::test::app::run_of_five_days(), QStringLiteral("Late"));
  mov::test::app::shift(rig.projects, late, 0.0, 48h);
  Screen screen{rig};
  rig.select_gauge();
  REQUIRE(rig.has_rows(2));
  screen.frame();
  screen.harness.click(*item_named(screen.harness, "allMeasures"));
  QObject& dialog = *mov::test::popup_named(screen.harness, "measuresDialog");
  REQUIRE(mov::test::wait_until_opened(dialog));
  CHECK(dialog.property("subtitle").toString() == rig.card.subtitle());
  const auto part = [&dialog](const char* name) {
    return mov::test::item_in(
        *mov::test::part(dialog, "contentItem")->parentItem(), name);
  };
  CHECK(part("measuresGauge")->property("text").toString() ==
        QStringLiteral("Observed: Pensacola"));
  for (int row = 0; row < rig.card.measures()->count(); ++row) {
    CAPTURE(row);
    QQuickItem* const measure =
        part(QStringLiteral("measure%1").arg(row).toLatin1());
    CHECK(mov::test::accessible_description(*measure) ==
          rig.card.measures()->rows()[static_cast<std::size_t>(row)].meaning);
  }

  SECTION("at the same times") {
    const QString own = rig.rows()[0].count;
    screen.frame();
    CHECK_FALSE(screen.shows("comparisonTime"));
    QQuickItem* const same = part("sameTimes");
    REQUIRE(same->isVisible());
    CHECK(same->property("text").toString() ==
          QStringLiteral("Same times for both runs"));
    CHECK_FALSE(same->property("checked").toBool());
    screen.harness.click(*same);
    CHECK(rig.card.sameTimes());
    CHECK(rig.rows()[0].count != own);
    CHECK(rig.rows()[0].count == rig.rows()[1].count);
    CHECK(same->property("checked").toBool());
    // The table says so while the dialog is closed too.
    screen.frame();
    CHECK(screen.text("comparisonTime") ==
          QStringLiteral("At the times that both runs have"));
  }
  SECTION("they can be saved") {
    screen.harness.click(*part("exportStatisticsButton"));
    CHECK(screen.harness.root().property("exportsAsked").toInt() == 1);
  }
  SECTION("Done closes it") {
    screen.harness.click(*part("doneButton"));
    CHECK(mov::test::wait_until_closed(dialog));
  }
  SECTION("it goes with the runs") {
    rig.projects.remove(1);
    rig.projects.remove(0);
    CHECK(mov::test::wait_until_closed(dialog));
  }
}

TEST_CASE("The statistics are saved from their dialog",
          "[ui][comparison][export]") {
  const mov::test::ScratchDir dir;
  mov::test::ShellRig rig{dir.path(), mov::test::ShellWindow::usual,
                          mov::test::app::answer_every_hour};
  mov::app::AppState& state = rig.state();
  state.stationLayers()->install<mov::core::provider::Coops>(
      mov::test::four_coops_layer());
  mov::test::app::without_other_networks(*state.stationLayers());
  const QObject& dialog =
      *mov::test::popup_named(rig.harness, "measuresDialog");
  const auto* const save =
      dialog.findChild<QQuickItem*>(QStringLiteral("exportStatisticsButton"));
  REQUIRE(save != nullptr);
  CHECK_FALSE(save->isEnabled());

  static_cast<void>(add_run(*state.projectLayers(),
                            mov::test::app::run_of_five_days(),
                            QStringLiteral("Fine mesh")));
  state.selection()->select(mov::test::app::pensacola());
  const auto days = mov::test::app::five_days();
  state.query()->setCustomRange(days.begin().time_since_epoch().count(),
                                days.end().time_since_epoch().count());
  const ComparisonCard& card = *state.comparisonCard();
  REQUIRE(mov::test::drive_until(
      [&] { return card.on_screen() and card.is_settled(); }, 30s));
  REQUIRE(QMetaObject::invokeMethod(
      mov::test::popup_named(rig.harness, "measuresDialog"), "open"));
  REQUIRE(mov::test::wait_until_opened(dialog));
  REQUIRE(save->isEnabled());
  mov::test::click_as_shown(rig.harness, *save);
  CHECK(rig.counter("saveFileRequests") == 1);
  CHECK(rig.shell().property("lastSaveFile").toUrl().fileName() ==
        QStringLiteral("statistics-Pensacola.csv"));

  mov::app::FileSaver& saver = *state.fileSaver();
  CHECK(saver.pending());
  const std::filesystem::path file = dir / "statistics.csv";
  saver.saveTo(QUrl::fromLocalFile(QString::fromStdString(file.string())));
  REQUIRE(mov::test::drive_until([&] { return not saver.busy(); }, 30s));
  CHECK(mov::test::read_bytes(file).contains("Fine mesh,"));
}

TEST_CASE("What is read of a run's measures", "[ui][details][comparison]") {
  CardRig rig{mov::test::app::answer_every_hour};
  rig.projects.remove(0);
  static_cast<void>(add_run(rig.projects,
                            mov::test::app::run_of_level([](double hours) {
                              return (0.1 * hours) + 0.5;
                            }),
                            QStringLiteral("Above")));
  Screen screen{rig};
  rig.select_gauge();
  REQUIRE(rig.has_rows(1));
  screen.frame();
  CHECK(screen.text("statisticsMeasures") ==
        QStringLiteral("Bias +0.5 m · RMSE 0.5 m · R² 1.00"));
  CHECK(screen.text("statisticsPeak") ==
        QStringLiteral("Peak highest at the end"));

  screen.harness.click(*item_named(screen.harness, "allMeasures"));
  QObject& dialog = *mov::test::popup_named(screen.harness, "measuresDialog");
  REQUIRE(mov::test::wait_until_opened(dialog));
  screen.frame();
  const auto name = [&dialog](const char* row) {
    return mov::test::accessible_name(*mov::test::item_in(
        *mov::test::part(dialog, "contentItem")->parentItem(), row));
  };
  CHECK(name("measure0") == QStringLiteral("Matched times: 120"));
  CHECK(name("measure1") == QStringLiteral("Bias: +0.5 m"));
  CHECK(name("measure2") == QStringLiteral("RMSE: 0.5 m"));
}

TEST_CASE("The statistics beside the expanded chart are of the time chosen",
          "[ui][details][comparison]") {
  CardRig rig{mov::test::app::answer_every_hour};
  rig.projects.remove(0);
  Screen screen{rig};
  rig.select_gauge();
  REQUIRE(rig.settle());
  screen.frame();
  CHECK_FALSE(screen.shows("comparisonBlock"));
  CHECK_FALSE(screen.shows("statisticsTime"));
  CHECK_FALSE(screen.shows("detailsStatsTime"));
  CHECK_FALSE(screen.shows("statisticsMeasuresLink"));

  auto& control = *item_named(screen.harness, "statisticsOf");
  CHECK(control.property("currentIndex").toInt() == 0);
  screen.harness.click(*mov::test::container_item(control, 1));
  CHECK(rig.card.ofWindow());
  rig.details.chart()->zoomAt(0.5, 0.25);
  rig.time.advance(ComparisonCard::settle_time);
  REQUIRE(rig.until([&rig] { return rig.card.is_settled(); }));
  screen.frame();
  const QString window = QStringLiteral(
      "In the window: Sep 15, 2020, 21:00 – Sep 17, 2020, 03:00");
  CHECK(screen.shows("statisticsTime"));
  CHECK(screen.text("statisticsTime") == window);
  CHECK(mov::test::accessible_name(
            *item_named(screen.harness, "statisticsTile0")) == rig.tiles()[0]);
  CHECK(rig.tiles()[0].contains(QStringLiteral("7.4 m")));
  // Details has the same tiles, and says of what they are.
  CHECK(screen.shows("detailsStats"));
  CHECK(screen.text("detailsStatsTime") == window);
  screen.harness.click(*mov::test::container_item(control, 0));
  CHECK_FALSE(rig.card.ofWindow());
}
