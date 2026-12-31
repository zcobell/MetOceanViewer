// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The scatter plot of high-water marks in the Shell: its card, the ways to it
// and out of it, its keys, and the expanded one (src/ui/qml/HwmPlotCard.qml,
// ScatterPlot.qml, ExpandedPlot.qml). What it says of a layer is
// tests/app/test_hwm_plot.cpp's; its pixels are
// test_scatter_plot_pixels.cpp's.

#include <QColor>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <QUrl>
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <tuple>
#include <vector>

#include "../app/hwm_fixtures.hpp"
#include "../app/project_layer_fixtures.hpp"
#include "control_checklist.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/compare.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/file_saver.hpp"
#include "mov/app/hwm_export.hpp"
#include "mov/app/hwm_legend.hpp"
#include "mov/app/hwm_plot_panel.hpp"
#include "mov/app/hwm_plot_surface.hpp"
#include "mov/app/hwm_plot_types.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/map_marks.hpp"
#include "mov/app/map_pointer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/side_panel_state.hpp"
#include "mov/core/hwm.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/map_view.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/chart/mark_discs.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"
#include "shell_rig.hpp"

using namespace mov::test;
using namespace std::chrono_literals;

namespace {

[[nodiscard]] QString text_of(const QObject& item) {
  return item.property("text").toString();
}

/// The Shell with a layer of marks.
struct PlotRig {
  explicit PlotRig(
      ShellWindow size = ShellWindow::usual,
      const std::vector<mov::core::HighWaterMark>& marks = app::spread_marks())
      : shell{dir.path(), size},
        id{app::add_marks(projects(), QStringLiteral("Ivan"), marks)} {}

  [[nodiscard]] QuickHarness& harness() { return shell.harness; }
  [[nodiscard]] mov::app::ProjectLayerListModel& projects() {
    return *shell.state().projectLayers();
  }
  [[nodiscard]] mov::app::Selection& selection() {
    return *shell.state().selection();
  }
  [[nodiscard]] mov::app::HwmPlotPanel& panel() {
    return *shell.state().hwmPlot();
  }
  [[nodiscard]] QQuickItem& frame() {
    return *item_named(harness(), "detailsFrame");
  }
  [[nodiscard]] QQuickItem& plot() { return *item_in(frame(), "scatterPlot"); }
  /// Opens the plot, laid out.
  void open() {
    panel().open(id);
    REQUIRE(drive_until(
        [&] {
          return frame().isVisible() and panel().card()->side() > 200.0 and
                 not panel().card()->discs().isEmpty();
        },
        5s));
  }
  [[nodiscard]] QObject& open_expanded() {
    harness().click(*item_in(frame(), "expandButton"));
    QObject* const dialog = popup_named(harness(), "expandedPlotDialog");
    REQUIRE(wait_until_opened(*dialog));
    REQUIRE(drive_until(
        [&] { return not panel().expanded()->discs().isEmpty(); }, 5s));
    return *dialog;
  }
  /// Where the plot in `square` has a mark of these heights, in the window.
  [[nodiscard]] static QPointF place(const QQuickItem& square, double observed,
                                     double modeled) {
    return square.mapToScene({square.width() * observed / 5.0,
                              square.height() * (1.0 - (modeled / 5.0))});
  }
  [[nodiscard]] mov::view::HwmRef mark(std::uint32_t i) const {
    return {.layer = id, .mark = i};
  }

  ScratchDir dir;
  ShellRig shell;
  mov::view::LayerId id;
};

}  // namespace

// ---- The discs ----

TEST_CASE("The edges of a class lie under all its discs",
          "[ui][scatter_plot]") {
  mov::ui::DiscMesh mesh;
  const std::array<QPointF, 2> centers{QPointF{10, 10}, QPointF{20, 10}};
  mov::ui::add_discs(mesh, centers,
                     {.radius = 5.0,
                      .edge_width = 1.0,
                      .fill = QColor{10, 20, 30},
                      .edge = QColor{40, 50, 60}});
  // Two edges, then two fills, of 16 corners and 14 triangles each.
  CHECK(mesh.corners.size() == 2 * 2 * 16);
  CHECK(mesh.triangles.size() == 2 * 2 * 14 * 3);
  CHECK(std::ranges::max(mesh.triangles) + 1 == mesh.corners.size());
  CHECK(mesh.corners[0].x == 15.0F);
  CHECK(mesh.corners[0].r == 40);
  CHECK(mesh.corners[16].x == 25.0F);
  CHECK(mesh.corners[16].r == 40);
  CHECK(mesh.corners[32].x == 14.0F);
  CHECK(mesh.corners[32].r == 10);
}

TEST_CASE("A class without a color has no discs", "[ui][scatter_plot]") {
  mov::ui::MarkDiscs item;
  item.setDiscs({{.hwm_class = mov::app::HwmClass{mov::core::HwmCategory::bin7},
                  .centers = {{1, 1}}}});
  CHECK(item.mesh().corners.empty());
  item.setClassColors({Qt::red});
  CHECK(item.mesh().corners.empty());
  item.setClassColors(QList<QColor>(8, Qt::red));
  CHECK(item.mesh().corners.size() == 32);
}

TEST_CASE("More discs than a mesh can have are not drawn, and it is said",
          "[ui][scatter_plot]") {
  using mov::ui::MarkDiscs;
  // 16 corners of 12 bytes and 14 triangles of 12 bytes, for edge and fill.
  constexpr std::size_t bytes = 2 * ((16 * 12) + (14 * 12));
  CHECK(MarkDiscs::max_discs * bytes <= std::numeric_limits<int>::max());
  CHECK((MarkDiscs::max_discs + 1) * bytes > std::numeric_limits<int>::max());

  MarkDiscs item;
  item.setClassColors(QList<QColor>(8, Qt::red));
  item.setDiscs({{.hwm_class = mov::app::HwmClass{mov::core::HwmCategory::bin7},
                  .centers = QList<QPointF>(
                      static_cast<qsizetype>(MarkDiscs::max_discs) + 1)}});
  CHECK(item.tooMany());
  CHECK(item.mesh().corners.empty());
  item.setDiscs({{.hwm_class = mov::app::HwmClass{mov::core::HwmCategory::bin7},
                  .centers = {{1, 1}}}});
  CHECK_FALSE(item.tooMany());
  CHECK(item.mesh().corners.size() == 32);
}

// ---- The card ----

TEST_CASE("The scatter plot has the card, from the layer's menu",
          "[ui][scatter_plot]") {
  PlotRig rig;
  QuickHarness& harness = rig.harness();
  rig.shell.state().sidePanel()->setOpen(true);
  QQuickItem* row = nullptr;
  REQUIRE(drive_until(
      [&] {
        row = harness.find(QStringLiteral("projectRow0"));
        return row != nullptr;
      },
      5s));
  auto* const menu = row->findChild<QObject*>("hwmMenu");
  REQUIRE(menu != nullptr);
  auto* const entry = menu->findChild<QObject*>("scatterPlot");
  REQUIRE(entry != nullptr);
  CHECK(text_of(*entry) == QStringLiteral("Scatter plot"));
  REQUIRE(QMetaObject::invokeMethod(entry, "triggered"));
  REQUIRE(drive_until([&] { return rig.frame().isVisible(); }, 5s));

  QQuickItem& frame = rig.frame();
  CHECK(text_of(*item_in(*item_in(frame, "hwmPlotHeading"), "cardTitle")) ==
        QStringLiteral("Ivan"));
  CHECK(item_in(frame, "hwmPlotCard")->isVisible());
  CHECK(item_in(frame, "expandButton")->isVisible());
  for (const char* const other :
       {"favoriteButton", "compareButton", "refreshButton",
        "downloadDataButton", "backButton", "detailsPanel", "hwmPanel"}) {
    CAPTURE(other);
    CHECK_FALSE(item_in(frame, other)->isVisible());
  }
  const QString tree = harness.accessibility_tree();
  CHECK(tree.contains(QStringLiteral("Chart \"Scatter plot of Ivan\"")));
  for (const char* const line :
       {"Marks: 5", "Dry, left out: 1", "Slope: 1.01", "Intercept: 0",
        "Average error: +0.10 m", "Regression, y = 1.01 x",
        "Modeled = observed", "Average error ± 2 σ"}) {
    CAPTURE(line);
    CHECK(tree.contains(QString::fromUtf8(line)));
  }

  harness.click(*item_in(frame, "detailsCloseButton"));
  CHECK_FALSE(rig.panel().active());
  CHECK(drive_until([&] { return not frame.isVisible(); }, 5s));
}

TEST_CASE("A mark's card leads to the plot, and the plot back",
          "[ui][scatter_plot]") {
  PlotRig rig;
  QuickHarness& harness = rig.harness();
  rig.selection().select(rig.mark(1));
  QQuickItem& frame = rig.frame();
  REQUIRE(drive_until([&] { return frame.isVisible(); }, 5s));
  const QQuickItem& way = *item_in(frame, "scatterPlotButton");
  // Under the numbers, once the card is laid out and as high as they need.
  REQUIRE(drive_until(
      [&] {
        const QRectF place =
            way.mapRectToItem(&frame, QRectF{0, 0, way.width(), way.height()});
        const QQuickItem& numbers = *item_in(frame, "modeledTile");
        return way.isVisible() and numbers.height() > 0.0 and
               place.top() > numbers.mapToItem(&frame, QPointF{0, 0}).y() +
                                 numbers.height() and
               place.bottom() < frame.height();
      },
      5s));
  harness.click(way);
  REQUIRE(drive_until(
      [&] { return item_in(frame, "hwmPlotCard")->isVisible(); }, 5s));
  CHECK_FALSE(item_in(frame, "hwmPanel")->isVisible());
  CHECK(item_in(rig.plot(), "chosenMark")->isVisible());
  CHECK_FALSE(item_in(rig.plot(), "pointedMark")->isVisible());

  const QQuickItem& back = *item_in(frame, "backButton");
  CHECK(text_of(back) == QStringLiteral("Back to Mark 2 of ivan_marks.csv"));
  // Until the header is laid out it lies where Close is: they are to stand in
  // their order, none over another.
  const std::array<const QQuickItem*, 3> buttons{
      &back, item_in(frame, "expandButton"),
      item_in(frame, "detailsCloseButton")};
  const auto apart = [](const QQuickItem* left, const QQuickItem* right) {
    return left->isVisible() and right->isVisible() and left->width() > 0.0 and
           left->mapToScene({left->width(), 0.0}).x() <=
               right->mapToScene({0.0, 0.0}).x();
  };
  REQUIRE(drive_until(
      [&] {
        return apart(buttons[0], buttons[1]) and apart(buttons[1], buttons[2]);
      },
      5s));
  harness.click(back);
  CHECK(item_in(frame, "hwmPanel")->isVisible());
  CHECK(rig.selection().mark() == rig.mark(1));

  // Close ends both.
  rig.panel().openSelected();
  harness.click(*item_in(frame, "detailsCloseButton"));
  CHECK_FALSE(rig.selection().active());
  CHECK(drive_until([&] { return not frame.isVisible(); }, 5s));
}

TEST_CASE("The plot and the comparison end each other", "[ui][scatter_plot]") {
  PlotRig rig;
  const auto run =
      app::add_table(rig.projects(), app::run_table(), QStringLiteral("Run"));
  rig.shell.state().compare().set().add(
      mov::view::ProjectStationRef{.layer = run, .station = 0});
  mov::app::ComparePanel& compare = *rig.shell.state().comparePanel();
  rig.open();
  compare.setComparing(true);
  CHECK_FALSE(rig.panel().active());
  CHECK(item_in(rig.frame(), "compareContent")->isVisible());
  CHECK_FALSE(item_in(rig.frame(), "hwmPlotCard")->isVisible());
  rig.panel().open(rig.id);
  CHECK_FALSE(compare.comparing());
  CHECK(item_in(rig.frame(), "hwmPlotCard")->isVisible());
}

TEST_CASE("The band and the switch are the layer's settings",
          "[ui][scatter_plot]") {
  PlotRig rig;
  rig.open();
  QuickHarness& harness = rig.harness();
  const QQuickItem& frame = rig.frame();
  const QQuickItem& toggle = *item_in(frame, "throughZero");
  QQuickItem& band = *item_in(frame, "bandControl");
  CHECK(toggle.property("checked").toBool());
  CHECK(band.property("currentIndex").toInt() == 2);

  harness.click(toggle);
  CHECK_FALSE(rig.panel().throughZero());
  CHECK(harness.accessibility_tree().contains(
      QStringLiteral("Regression, y = 0.90 x + 0.38")));
  harness.click(*container_item(band, 0));
  CHECK(rig.panel().band() == 0);
  CHECK_FALSE(item_in(frame, "bandKey")->isVisible());
  // From elsewhere: the controls follow, though they were clicked.
  rig.panel().setThroughZero(true);
  rig.panel().setBand(3);
  CHECK(toggle.property("checked").toBool());
  CHECK(band.property("currentIndex").toInt() == 3);
}

TEST_CASE("The plot says why it is empty, or has no regression",
          "[ui][scatter_plot]") {
  auto dry = app::spread_marks();
  std::ranges::for_each(dry, [](mov::core::HighWaterMark& mark) {
    mark.modeled = mov::core::Dry{};
  });
  PlotRig rig{ShellWindow::usual, dry};
  rig.panel().open(rig.id);
  QQuickItem& nothing = *item_in(rig.plot(), "nothingPlotted");
  REQUIRE(drive_until([&] { return nothing.isVisible(); }, 5s));
  CHECK(text_of(nothing) == QStringLiteral("All 5 marks are dry"));
  CHECK_FALSE(item_in(rig.frame(), "expandButton")->isEnabled());
  CHECK_FALSE(item_in(rig.frame(), "noRegression")->isVisible());

  const auto one = app::add_marks(rig.projects(), QStringLiteral("One"),
                                  {app::spread_marks().front()});
  rig.panel().open(one);
  rig.panel().setThroughZero(false);
  CHECK_FALSE(nothing.isVisible());
  const QQuickItem& note = *item_in(rig.frame(), "noRegression");
  CHECK(note.isVisible());
  CHECK(text_of(note) == QStringLiteral("One wet mark: no regression"));
  CHECK_FALSE(item_in(rig.frame(), "regressionKey")->isVisible());
}

// ---- The marks ----

TEST_CASE("The pointer shows a mark's values, and a click selects it",
          "[ui][scatter_plot]") {
  PlotRig rig;
  rig.open();
  QuickHarness& harness = rig.harness();
  const QQuickItem& square = *item_in(rig.plot(), "plotSquare");
  const QQuickItem& readout = *item_in(rig.plot(), "markReadout");
  CHECK_FALSE(readout.isVisible());

  // Mark 4.
  harness.hover(PlotRig::place(square, 3.0, 3.2) + QPointF{2, 1});
  CHECK(readout.isVisible());
  CHECK(text_of(*item_in(rig.plot(), "readoutName")) ==
        QStringLiteral("Mark 4"));
  CHECK(item_in(rig.plot(), "pointedMark")->isVisible());
  CHECK(rig.shell.state().mapMarks()->hovered().name ==
        QStringLiteral("Mark 4 · +0.20 m"));
  // The card is in the plot, beside the mark.
  CHECK(readout.x() + readout.width() <= square.width());
  CHECK(readout.y() + readout.height() <= square.height());

  harness.hover(PlotRig::place(square, 4.0, 1.0));
  CHECK_FALSE(readout.isVisible());

  harness.click(PlotRig::place(square, 3.0, 3.2));
  CHECK(rig.selection().mark() == rig.mark(3));
  CHECK_FALSE(rig.panel().active());
  CHECK(item_in(rig.frame(), "hwmPanel")->isVisible());
}

TEST_CASE("The keys walk the plot, and Enter shows the mark's card",
          "[ui][scatter_plot]") {
  PlotRig rig;
  rig.open();
  QuickHarness& harness = rig.harness();
  QQuickItem& plot = rig.plot();
  plot.forceActiveFocus(Qt::TabFocusReason);
  const auto name_after = [&](Qt::Key key) {
    harness.press_key(key);
    return rig.panel().pointed().name;
  };
  CHECK(name_after(Qt::Key_Right) == "Mark 1");
  CHECK(name_after(Qt::Key_Right) == "Mark 2");
  CHECK(name_after(Qt::Key_Up) == "Mark 4");
  CHECK(name_after(Qt::Key_End) == "Mark 5");
  CHECK(name_after(Qt::Key_Home) == "Mark 1");
  CHECK(plot.property("walking").toBool());
  CHECK(name_after(Qt::Key_Escape) == "");
  CHECK(rig.panel().active());
  CHECK(plot.hasActiveFocus());

  CHECK(name_after(Qt::Key_Left) == "Mark 5");
  harness.press_key(Qt::Key_Return);
  CHECK(rig.selection().mark() == rig.mark(4));
  CHECK_FALSE(rig.panel().active());
  // The focus stays in the card.
  CHECK(drive_until(
      [&] {
        return item_in(rig.frame(), "detailsCloseButton")->hasActiveFocus();
      },
      5s));
}

TEST_CASE("The plot does not walk where only the map's pointer is on a mark",
          "[ui][scatter_plot]") {
  PlotRig rig;
  rig.open();
  QuickHarness& harness = rig.harness();
  mov::app::AppState& state = rig.shell.state();
  const MapView view{.centre = app::spread_marks()[1].location,
                     .zoom = 8,
                     .width = 800,
                     .height = 600};
  state.mapCamera()->setView(view.box());
  QQuickItem& plot = rig.plot();
  plot.forceActiveFocus(Qt::TabFocusReason);
  harness.press_key(Qt::Key_Right);
  CHECK(plot.property("walking").toBool());
  harness.press_key(Qt::Key_Escape);
  CHECK_FALSE(plot.property("walking").toBool());

  state.mapPointer()->hoverAt(view.pixel_of(view.centre));
  REQUIRE(rig.panel().pointed().name == QStringLiteral("Mark 2"));
  CHECK_FALSE(plot.property("walking").toBool());
  // Enter expands the plot, as with no mark pointed at.
  harness.press_key(Qt::Key_Return);
  CHECK(rig.panel().active());
  CHECK_FALSE(rig.selection().active());
  CHECK(wait_until_opened(*popup_named(harness, "expandedPlotDialog")));
}

TEST_CASE("A pointer that rests on the plot leaves the keys their mark",
          "[ui][scatter_plot]") {
  PlotRig rig;
  rig.open();
  QuickHarness& harness = rig.harness();
  const QQuickItem& square = *item_in(rig.plot(), "plotSquare");
  const QPointF nowhere = PlotRig::place(square, 4.0, 1.0);
  rig.plot().forceActiveFocus(Qt::TabFocusReason);
  harness.press_key(Qt::Key_Home);
  // It comes to lie there as the plot opens under it, and is told again.
  harness.hover(nowhere);
  harness.hover(nowhere);
  CHECK(rig.panel().pointed().name == QStringLiteral("Mark 1"));
  harness.hover(nowhere + QPointF{1, 0});
  CHECK_FALSE(rig.panel().pointed().shown);
}

// ---- Expanded ----

TEST_CASE("The expanded plot has its own size and the same settings",
          "[ui][scatter_plot]") {
  const bool narrow = GENERATE(false, true);
  CAPTURE(narrow);
  PlotRig rig{narrow ? ShellWindow::narrowest : ShellWindow::usual};
  rig.open();
  const double in_card = rig.panel().card()->side();
  const QObject& dialog = rig.open_expanded();
  const QQuickItem& body = *part(dialog, "contentItem");
  CHECK(dialog.property("title").toString() == QStringLiteral("Ivan"));
  const double side = rig.panel().expanded()->side();
  CHECK(side > in_card);
  // One of them draws.
  CHECK_FALSE(rig.panel().card()->active());
  CHECK(rig.panel().card()->discs().isEmpty());

  // All of the plot, and the classes beside it, are in the dialog.
  const QQuickItem& plot = *item_in(body, "expandedPlot");
  const QRectF room{0, 0, body.width(), body.height()};
  CHECK(room.contains(plot.mapRectToItem(
      &body, QRectF{0, 0, plot.width(), plot.implicitHeight()})));
  const QQuickItem& bars = *item_in(body, "classBars");
  CHECK(bars.width() >= 190.0);
  CHECK(bars.mapToItem(&body, {0, 0}).x() >=
        plot.mapToItem(&body, {plot.property("gutter").toDouble() + side, 0})
            .x());
  CHECK(rig.harness().accessibility_tree().contains(
      QStringLiteral("0.5 to 1.0 m, 1 mark")));

  rig.harness().click(*item_in(body, "throughZero"));
  CHECK_FALSE(rig.panel().throughZero());

  rig.harness().click(*item_in(body, "plotClassesButton"));
  QObject* const classes = popup_named(rig.harness(), "classesDialog");
  REQUIRE(wait_until_opened(*classes));
}

TEST_CASE("Escape ends the walk in the expanded plot, then closes it",
          "[ui][scatter_plot]") {
  PlotRig rig;
  rig.open();
  QuickHarness& harness = rig.harness();
  QObject& dialog = rig.open_expanded();
  // It has the focus.
  harness.press_key(Qt::Key_Right);
  CHECK(rig.panel().pointed().shown);
  harness.press_key(Qt::Key_Escape);
  CHECK_FALSE(rig.panel().pointed().shown);
  CHECK(dialog.property("opened").toBool());
  harness.press_key(Qt::Key_Escape);
  CHECK(
      drive_until([&] { return not dialog.property("visible").toBool(); }, 5s));
  CHECK(rig.panel().active());
  CHECK(drive_until([&] { return rig.panel().card()->active(); }, 5s));
}

TEST_CASE("Selecting a mark in the expanded plot closes it",
          "[ui][scatter_plot]") {
  PlotRig rig;
  rig.open();
  QObject& dialog = rig.open_expanded();
  rig.harness().press_key(Qt::Key_Home);
  rig.harness().press_key(Qt::Key_Return);
  CHECK(rig.selection().mark() == rig.mark(0));
  CHECK(
      drive_until([&] { return not dialog.property("visible").toBool(); }, 5s));
  CHECK(item_in(rig.frame(), "hwmPanel")->isVisible());
}

// ---- Export ----

TEST_CASE("The plot and its marks are saved from the plot's menus",
          "[ui][scatter_plot][export]") {
  PlotRig rig;
  rig.open();
  QuickHarness& harness = rig.harness();
  const bool expanded = GENERATE(false, true);
  CAPTURE(expanded);
  const QQuickItem& button =
      expanded ? *item_in(*part(rig.open_expanded(), "contentItem"),
                          "exportPlotButton")
               : *item_in(rig.frame(), "exportPlotButton");
  CHECK(button.isVisible());
  CHECK(text_of(button) == QStringLiteral("Export"));
  auto* const menu = button.findChild<QObject*>("hwmExportMenu");
  REQUIRE(menu != nullptr);
  const QObject& shell = rig.shell.shell();
  int asked = 0;
  for (const auto& [row, says, file, filter] :
       {std::tuple{"exportPlotPng", "Plot as PNG image…", "scatter-Ivan.png",
                   "PNG image (*.png)"},
        std::tuple{"exportPlotPdf", "Plot as PDF…", "scatter-Ivan.pdf",
                   "PDF (*.pdf)"},
        std::tuple{"exportMarks", "Marks as CSV…", "marks-Ivan.csv",
                   "CSV (*.csv)"}}) {
    CAPTURE(row);
    click_as_shown(harness, button);
    REQUIRE(wait_until_opened(*menu));
    const auto* const entry = menu->findChild<QQuickItem*>(row);
    REQUIRE(entry != nullptr);
    CHECK(text_of(*entry) == QString::fromUtf8(says));
    CHECK(entry->isEnabled());
    click_as_shown(harness, *entry);
    CHECK(rig.shell.counter("saveFileRequests") == ++asked);
    CHECK(shell.property("lastSaveFile").toUrl().fileName() ==
          QString::fromUtf8(file));
    CHECK(shell.property("lastSaveFilter").toString() ==
          QString::fromUtf8(filter));
    // Its save dialog is dismissed.
    rig.shell.state().fileSaver()->dropProposal();
    REQUIRE(drive_until([&] { return not menu->property("visible").toBool(); },
                        5s));
  }
}

// Not every platform's save dialog keeps the window from being used.
TEST_CASE("While a save dialog is open, nothing else is proposed",
          "[ui][scatter_plot][export]") {
  PlotRig rig;
  rig.open();
  QObject& shell = rig.shell.shell();
  mov::app::FileSaver& saver = *rig.shell.state().fileSaver();
  const auto save_marks = [&] {
    REQUIRE(QMetaObject::invokeMethod(
        &shell, "saveMarks",
        Q_ARG(mov::app::LayerKey, mov::app::LayerKey{rig.id})));
  };
  save_marks();
  CHECK(rig.shell.counter("saveFileRequests") == 1);
  REQUIRE(QMetaObject::invokeMethod(
      &shell, "savePlot",
      Q_ARG(int, static_cast<int>(mov::app::HwmExport::PlotFormat::Png))));
  CHECK(rig.shell.counter("saveFileRequests") == 1);
  const std::filesystem::path file = rig.dir / "marks.csv";
  saver.saveTo(QUrl::fromLocalFile(QString::fromStdString(file.string())));
  REQUIRE(drive_until([&] { return not saver.busy(); }, 30s));
  CHECK(mov::test::read_bytes(file).starts_with("longitude,latitude,"));
  save_marks();
  CHECK(rig.shell.counter("saveFileRequests") == 2);
}

TEST_CASE("A layer's marks are saved from its menu",
          "[ui][scatter_plot][export]") {
  PlotRig rig;
  rig.shell.state().sidePanel()->setOpen(true);
  QQuickItem* row = nullptr;
  REQUIRE(drive_until(
      [&] {
        row = rig.harness().find(QStringLiteral("projectRow0"));
        return row != nullptr;
      },
      5s));
  auto* const menu = row->findChild<QObject*>("hwmMenu");
  REQUIRE(menu != nullptr);
  auto* const entry = menu->findChild<QObject*>("exportMarks");
  REQUIRE(entry != nullptr);
  CHECK(text_of(*entry) == QStringLiteral("Export marks as CSV…"));
  REQUIRE(QMetaObject::invokeMethod(entry, "triggered"));
  REQUIRE(drive_until(
      [&] { return rig.shell.counter("saveFileRequests") == 1; }, 5s));
  CHECK(rig.shell.shell().property("lastSaveFile").toUrl().fileName() ==
        QStringLiteral("marks-Ivan.csv"));
  // Its plot need not be open.
  CHECK_FALSE(rig.panel().active());
}

TEST_CASE("While a file is saved, the plot's menu leads to the way to stop it",
          "[ui][scatter_plot][export]") {
  PlotRig rig;
  rig.open();
  mov::app::FileSaver& saver = *rig.shell.state().fileSaver();
  GlobalPool pool{1};
  pool.hold(1);
  REQUIRE_FALSE(rig.shell.state().hwmExport()->proposeMarks(rig.id).isEmpty());
  saver.saveTo(QUrl::fromLocalFile(
      QString::fromStdString((rig.dir / "marks.csv").string())));
  REQUIRE(saver.busy());
  const QQuickItem& button = *item_in(rig.frame(), "exportPlotButton");
  auto* const menu = button.findChild<QObject*>("hwmExportMenu");
  click_as_shown(rig.harness(), button);
  REQUIRE(wait_until_opened(*menu));
  click_as_shown(rig.harness(), *menu->findChild<QQuickItem*>("exportPlotPng"));
  CHECK(rig.shell.counter("saveFileRequests") == 0);
  QObject* const dialog = popup_named(rig.harness(), "exportDialog");
  CHECK(wait_until_opened(*dialog));
  CHECK(saver.busy());
  pool.release();
  CHECK(drive_until([&] { return not saver.busy(); }, 30s));
}

TEST_CASE("Of marks that are all dry there is a file, but no image",
          "[ui][scatter_plot][export]") {
  PlotRig rig{ShellWindow::usual, {app::observed_mark(1.0, std::nullopt)}};
  rig.panel().open(rig.id);
  const QQuickItem& button = *item_in(rig.frame(), "exportPlotButton");
  auto* const menu = button.findChild<QObject*>("hwmExportMenu");
  REQUIRE(menu != nullptr);
  CHECK_FALSE(menu->findChild<QQuickItem*>("exportPlotPng")->isEnabled());
  CHECK_FALSE(menu->findChild<QQuickItem*>("exportPlotPdf")->isEnabled());
  CHECK(menu->findChild<QQuickItem*>("exportMarks")->isEnabled());
}
