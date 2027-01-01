// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The export dialog (src/ui/qml/ExportDialog.qml; docs/chart-design.md §7.4)
// in the Shell, over the recorded chart of a gauge: the button in Details and
// the Export command open it; the formats the chart does not fit are disabled
// and say why, asked again as the choices and the chart change; Export asks
// Main.qml for a file; while one is written it can be cancelled there. The
// question before a quit while a file is written (QuitDialog.qml), and the end
// of the session (mov/ui/session_end.hpp). Then Main.qml's save dialog
// (ExportFileDialog.qml) with Qt's own dialog, the one the offscreen platform
// has: which name it asks about before it replaces a file.

#include <private/qguiapplication_p.h>
#include <private/qobject_p.h>

#include <QAccessible>
#include <QByteArray>
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QFocusEvent>
#include <QGuiApplication>
#include <QImage>
#include <QList>
#include <QMetaObject>
#include <QMouseEvent>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <QUrl>
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "../app/chart_test_support.hpp"
#include "../app/hwm_fixtures.hpp"
#include "../app/project_layer_fixtures.hpp"
#include "control_checklist.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/details.hpp"
#include "mov/app/export.hpp"
#include "mov/app/file_saver.hpp"
#include "mov/app/hwm_plot_panel.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/quit_guard.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/app/sessions.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/toast.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/io/file_type.hpp"
#include "mov/test/file_text.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/session_end.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"
#include "shell_rig.hpp"
#include "station_rig.hpp"

using namespace mov::test;

namespace {

constexpr std::chrono::seconds patience{5};

/// The rows of the format list, as the dialog shows them.
enum FormatRow : int { csv, imeds, station_netcdf, png, pdf };
/// The gauge's series.
enum SeriesRow : int { observed, predicted, residual };

/// The gauge's chart, observed and predicted shown, the residual hidden, and
/// the dialog over it.
struct ExportRig {
  explicit ExportRig(ShellWindow size = ShellWindow::usual)
      : shell{dir.path(), size, providers::answer} {
    shell.state().stationLayers()->install<mov::core::provider::Coops>(four_coops_layer(
        R"({"id":"8729840","name":"Pensacola","lon":-87.2112,"lat":30.4044,"coops":{"observed":["six_minute"],"predictions":"any_interval"}})"));
    open_chart(shell, "8729840");
    REQUIRE(series().rowCount({}) == 3);
  }

  [[nodiscard]] QuickHarness& harness() { return shell.harness; }
  [[nodiscard]] mov::app::Export& exporter() {
    return *shell.state().exporter();
  }
  [[nodiscard]] mov::app::FileSaver& saver() {
    return *shell.state().fileSaver();
  }
  [[nodiscard]] mov::app::Chart& chart() {
    return *shell.state().details()->chart();
  }
  [[nodiscard]] mov::app::SeriesListModel& series() {
    return *shell.state().details()->series();
  }
  [[nodiscard]] QObject& dialog() const {
    return *popup_named(shell.harness, "exportDialog");
  }
  [[nodiscard]] QQuickItem& item(const char* name) const {
    return *item_named(shell.harness, name);
  }
  /// Opens the dialog as a click on the button in Details does.
  void open() {
    harness().click(item("downloadDataButton"));
    REQUIRE(wait_until_opened(dialog()));
  }
  [[nodiscard]] QQuickItem& format(FormatRow row) const {
    const QList<QQuickItem*> all = container_items(item("formatList"));
    REQUIRE(all.size() == 5);
    // The rows' heights follow their captions a frame before their places do.
    REQUIRE(drive_until(
        [&all] {
          return std::ranges::adjacent_find(
                     all, [](const QQuickItem* above, const QQuickItem* below) {
                       return below->y() < above->y() + above->height();
                     }) == all.end();
        },
        patience));
    return *all[row];
  }
  [[nodiscard]] int chosen_format() const {
    return item("formatList").property("currentIndex").toInt();
  }
  /// The caption of a format's row: what it holds, or why it cannot.
  [[nodiscard]] QString caption(FormatRow row) const {
    return format(row).property("caption").toString();
  }
  /// Clicks option `index` of the segmented control `name`.
  void choose(const char* name, int index) {
    harness().click(*container_items(item(name)).at(index));
  }
  /// Exports the open dialog's choices to the file `name`, and reads it.
  [[nodiscard]] QByteArray written(const char* name) {
    harness().click(item("exportButton"));
    REQUIRE(wait_until_closed(dialog()));
    const QString file =
        QDir{QString::fromStdU16String(dir.path().generic_u16string())}
            .filePath(QString::fromLatin1(name));
    saver().saveTo(QUrl::fromLocalFile(file));
    REQUIRE(drive_until([this] { return not saver().busy(); },
                        std::chrono::seconds{30}));
    QFile read{file};
    REQUIRE(read.open(QIODevice::ReadOnly));
    return read.readAll();
  }
  [[nodiscard]] QUrl asked_file() const {
    return shell.shell().property("lastSaveFile").toUrl();
  }
  [[nodiscard]] QString asked_filter() const {
    return shell.shell().property("lastSaveFilter").toString();
  }

  ScratchDir dir;
  ShellRig shell;
};

/// Starts an export of the chart to `file`. Its first task runs on the global
/// pool, so while a GlobalPool holds that it stays under way.
void start_export(
    ExportRig& rig, const std::filesystem::path& file,
    mov::app::Export::Format format = mov::app::Export::Format::Csv) {
  using mov::app::Export;
  REQUIRE_FALSE(rig.exporter()
                    .propose(Export::Scope::Station, format,
                             Export::Series::Shown, Export::Range::Whole)
                    .isEmpty());
  rig.saver().saveTo(
      QUrl::fromLocalFile(QString::fromStdU16String(file.generic_u16string())));
  REQUIRE(rig.saver().busy());
}

/// `item` (with its ancestors up to the window) is all inside `outer`.
bool inside(const QQuickItem& item, const QQuickItem& outer) {
  const auto rect = [](const QQuickItem& i) {
    return i.mapRectToScene(QRectF{0, 0, i.width(), i.height()});
  };
  return rect(outer).adjusted(-0.5, -0.5, 0.5, 0.5).contains(rect(item));
}

/// Where the dialog's footer begins, in the window.
[[nodiscard]] double footer_top(const ExportRig& rig) {
  return item_in(*part(rig.dialog(), "contentItem"), "footer")
      ->mapToScene(QPointF{})
      .y();
}
[[nodiscard]] double bottom_of(const QQuickItem& item) {
  return item.mapToScene(QPointF{0.0, item.height()}).y();
}

}  // namespace

// ---- What opens it ----

TEST_CASE(
    "The button in Details opens the export dialog and gets the focus back",
    "[ui][export]") {
  ExportRig rig;
  rig.open();
  CHECK(rig.dialog().property("subtitle").toString() ==
        rig.shell.state().details()->stationName());
  check_drawn_in_window(rig.harness(), rig.dialog());
  rig.harness().press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(rig.dialog()));
  CHECK(rig.item("downloadDataButton").hasActiveFocus());
  CHECK(rig.shell.counter("saveFileRequests") == 0);
}

TEST_CASE("The Export command opens the export dialog", "[ui][export]") {
  const ExportRig rig;
  REQUIRE(
      QMetaObject::invokeMethod(command(rig.shell, "exportData"), "trigger"));
  CHECK(wait_until_opened(rig.dialog()));
}

TEST_CASE("The export button waits for a chart", "[ui][export]") {
  const ScratchDir dir;
  ShellRig rig{dir.path()};  // every request ends in a 404
  rig.state().stationLayers()->install<mov::core::provider::Coops>(
      four_coops_layer());
  select_a_station(rig);
  const QQuickItem* const download =
      item_named(rig.harness, "downloadDataButton");
  REQUIRE(drive_until([&] { return download->isVisible(); }, patience));
  CHECK_FALSE(download->isEnabled());
}

TEST_CASE("The Export command is not for a chart behind a scatter plot",
          "[ui][export]") {
  ExportRig rig;
  const QObject& run = *command(rig.shell, "exportData");
  REQUIRE(run.property("enabled").toBool());
  mov::app::HwmPlotPanel& plot = *rig.shell.state().hwmPlot();
  plot.open(app::add_marks(*rig.shell.state().projectLayers(),
                           QStringLiteral("Ivan"), app::spread_marks()));
  CHECK_FALSE(run.property("enabled").toBool());

  // Its Cancel is the only way to end an export under way.
  GlobalPool pool{1};
  pool.hold(1);
  start_export(rig, rig.dir.path() / "a.csv");
  CHECK(run.property("enabled").toBool());
  pool.release();
  REQUIRE(drive_until([&] { return not rig.saver().busy(); }, patience));
  CHECK_FALSE(run.property("enabled").toBool());
  plot.close();
  CHECK(run.property("enabled").toBool());
}

// One save dialog at a time (FileSaver::pending). On macOS the menu bar can be
// reached while one is open, and elsewhere the window may be. The button stays
// enabled: disabled, it would lose the focus.
TEST_CASE("Nothing opens the export dialog while a save dialog is open",
          "[ui][export]") {
  ExportRig rig;
  CHECK(rig.item("downloadDataButton").isEnabled());
  using mov::app::Export;
  REQUIRE_FALSE(rig.exporter()
                    .propose(Export::Scope::Station, Export::Format::Csv,
                             Export::Series::Shown, Export::Range::Whole)
                    .isEmpty());
  CHECK_FALSE(command(rig.shell, "exportData")->property("enabled").toBool());
  rig.harness().click(rig.item("downloadDataButton"));
  CHECK_FALSE(rig.dialog().property("visible").toBool());
  CHECK(rig.item("downloadDataButton").hasActiveFocus());
  // Dismissed: the next can be chosen.
  rig.saver().dropProposal();
  CHECK(command(rig.shell, "exportData")->property("enabled").toBool());
  rig.open();
  CHECK(rig.item("exportButton").isEnabled());
}

// ---- Over the expanded chart ----

namespace {

/// The export dialog over the expanded chart, both opened from the keyboard,
/// whose crosshair is on the chart.
struct OverExpandedRig : ExportRig {
  OverExpandedRig() {
    open_from_keyboard(harness(), item("expandButton"), expanded());
    harness().press_key(Qt::Key_Right);
    REQUIRE(drive_until([this] { return keyed(); }, patience));
    open_from_keyboard(harness(), item("expandedExportButton"), dialog());
  }
  [[nodiscard]] const QObject& expanded() const {
    return *popup_named(shell.harness, "expandedChart");
  }
  [[nodiscard]] bool keyed() { return chart().expanded()->cursor().keyed; }
};

}  // namespace

TEST_CASE("Escape leaves the export dialog, then the expanded chart under it",
          "[ui][export]") {
  OverExpandedRig rig;
  rig.harness().press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(rig.dialog()));
  CHECK(is_open(rig.expanded()));
  CHECK(rig.keyed());
  CHECK(rig.item("expandedExportButton").hasActiveFocus());
  CHECK(focus_ring_shown(rig.item("expandedExportButton")));
  // The chart's own: first its crosshair.
  rig.harness().press_key(Qt::Key_Escape);
  CHECK(is_open(rig.expanded()));
  REQUIRE(drive_until([&rig] { return not rig.keyed(); }, patience));
  rig.harness().press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(rig.expanded()));
  CHECK(rig.item("expandButton").hasActiveFocus());
}

TEST_CASE("Export asks for a file with the expanded chart still open",
          "[ui][export]") {
  OverExpandedRig rig;
  rig.harness().click(rig.item("exportButton"));
  REQUIRE(wait_until_closed(rig.dialog()));
  CHECK(rig.shell.counter("saveFileRequests") == 1);
  CHECK(is_open(rig.expanded()));
  CHECK(rig.item("expandedExportButton").hasActiveFocus());
}

TEST_CASE("The export dialog names the computed series a file would not have",
          "[ui][export]") {
  ExportRig rig;
  auto& projects = *rig.shell.state().projectLayers();
  const mov::view::LayerId layer =
      app::add_table(projects, app::wind_table(), QStringLiteral("fort.72.nc"));
  rig.shell.state().selection()->select(
      mov::view::ProjectStationRef{.layer = layer, .station = 0});
  // Its two components, the speed and the direction.
  REQUIRE(
      drive_until([&rig] { return rig.series().rowCount({}) == 4; }, patience));
  rig.open();
  CHECK(rig.item("exportButton").isEnabled());
  const auto described = [&rig] {
    return QAccessible::queryAccessibleInterface(&rig.item("exportButton"))
        ->text(QAccessible::Description);
  };
  CHECK(described() ==
        QStringLiteral("2 computed series are not in this file"));
  const std::string tree = rig.harness().accessibility_tree().toStdString();
  INFO(tree);
  CHECK(
      tree.contains("    Grouping \"Not in this file\"\n"
                    "      StaticText \"Wind speed: computed from its "
                    "components\"\n"));
  // An image draws them.
  const Announcements announcements;
  rig.harness().click(rig.format(png));
  CHECK_FALSE(rig.item("leftOutList").isVisible());
  CHECK(described().isEmpty());
  CHECK(std::ranges::contains(announcements.heard(),
                              QStringLiteral("Every series is in this file"),
                              &Announcements::Heard::message));
}

TEST_CASE("The export dialog keeps the focus as the chart under it closes",
          "[ui][export]") {
  OverExpandedRig rig;
  rig.shell.state().selection()->clear();
  REQUIRE(wait_until_closed(rig.expanded()));
  CHECK(is_open(rig.dialog()));
  CHECK(rig.dialog().property("activeFocus").toBool());
  rig.harness().press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(rig.dialog()));
  CHECK(rig.item("fallback").hasActiveFocus());
}

// The event loop has not run since the close: what the chart unloaded still
// exists, and must take no key.
TEST_CASE("The first Escape after the chart closed is the export dialog's",
          "[ui][export]") {
  OverExpandedRig rig;
  REQUIRE(QMetaObject::invokeMethod(popup_named(rig.harness(), "expandedChart"),
                                    "close"));
  REQUIRE_FALSE(is_open(rig.expanded()));
  REQUIRE(is_open(rig.dialog()));
  rig.harness().press_key(Qt::Key_Escape);
  CHECK_FALSE(is_open(rig.dialog()));
  CHECK(rig.item("fallback").hasActiveFocus());
}

// ---- The choices ----

TEST_CASE("The export dialog's accessibility tree", "[ui][export]") {
  ExportRig rig;
  rig.open();
  const std::string tree = rig.harness().accessibility_tree().toStdString();
  const std::string expected =
      "  Dialog \"Export\" focused\n"
      "    StaticText \"Pensacola\"\n"
      "    Button \"Close\"\n"
      "    Grouping \"Format\"\n"
      "      RadioButton \"CSV\" checked\n"
      "      RadioButton \"IMEDS\" disabled\n"
      "      RadioButton \"Station netCDF\"\n"
      "      RadioButton \"PNG image\"\n"
      "      RadioButton \"PDF\"\n"
      "    Grouping \"Series\"\n"
      "      RadioButton \"Shown\" checked\n"
      "      RadioButton \"All\"\n"
      "    Grouping \"Time range\"\n"
      "      RadioButton \"Whole chart\" checked\n"
      "      RadioButton \"Visible window\"\n"
      "    Button \"Export…\"\n";
  INFO(tree);
  CHECK(tree.contains(expected));
}

TEST_CASE("Tab goes through the export dialog and round", "[ui][export]") {
  ExportRig rig;
  rig.open();
  CHECK(tab_through(rig.harness(), 6) ==
        QStringList{QStringLiteral("Close"), QStringLiteral("CSV"),
                    QStringLiteral("Shown"), QStringLiteral("Whole chart"),
                    QStringLiteral("Export…"), QStringLiteral("Close")});
}

TEST_CASE("A format the chart does not fit is disabled and says why",
          "[ui][export]") {
  ExportRig rig;
  rig.open();
  using mov::app::Export;
  const QString why =
      rig.exporter().refusal(Export::Scope::Station, Export::Format::Imeds,
                             Export::Series::Shown, Export::Range::Whole);
  REQUIRE(why.contains(QStringLiteral("one series per station")));
  // As the header does.
  CHECK(why.contains(QStringLiteral("station Pensacola ")));
  QQuickItem& refused = rig.format(imeds);
  CHECK_FALSE(refused.isEnabled());
  CHECK(text_item(refused, why)->isVisible());
  CHECK(accessible_description(refused) == why);
  // The others say what they hold.
  for (const FormatRow row : {csv, station_netcdf, png, pdf}) {
    CHECK(rig.format(row).isEnabled());
    CHECK_FALSE(rig.caption(row).isEmpty());
    CHECK(rig.caption(row) != why);
  }
  CHECK(rig.item("exportButton").isEnabled());
}

TEST_CASE("The formats are asked again as the choices and the chart change",
          "[ui][export]") {
  ExportRig rig;
  rig.series().setVisible(predicted, false);
  rig.open();
  REQUIRE(rig.format(imeds).isEnabled());

  SECTION("series") {
    rig.choose("seriesControl", 1);
    CHECK_FALSE(rig.format(imeds).isEnabled());
    rig.choose("seriesControl", 0);
    CHECK(rig.format(imeds).isEnabled());
  }
  SECTION("visibility") {
    rig.series().setVisible(predicted, true);
    CHECK_FALSE(rig.format(imeds).isEnabled());
  }
  SECTION("content") {
    rig.shell.state().selection()->clear();
    CHECK_FALSE(rig.format(imeds).isEnabled());
    CHECK(rig.caption(csv) == QStringLiteral("No station is selected."));
  }
  SECTION("range and window") {
    // A window after the last observation: nothing observed is in it.
    rig.choose("rangeControl", 1);
    CHECK(rig.format(imeds).isEnabled());
    rig.chart().zoomAt(1.0, 0.01);
    rig.chart().panToEnd();
    CHECK_FALSE(rig.format(imeds).isEnabled());
    CHECK(rig.caption(imeds) ==
          QStringLiteral("The chart has no data in this range."));
    // An empty chart can still be a picture. None stands in for the data: the
    // range would be locked.
    CHECK(rig.format(png).isEnabled());
    CHECK(rig.chosen_format() == csv);
    REQUIRE(rig.item("rangeControl").isEnabled());
    rig.choose("rangeControl", 0);
    CHECK(rig.format(imeds).isEnabled());
  }
}

TEST_CASE("The chart is asked as it is when the dialog opens again",
          "[ui][export]") {
  ExportRig rig;
  rig.open();
  REQUIRE_FALSE(rig.format(imeds).isEnabled());
  rig.harness().press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(rig.dialog()));
  rig.series().setVisible(predicted, false);
  rig.open();
  CHECK(rig.format(imeds).isEnabled());
}

TEST_CASE("A closed export dialog asks nothing while the chart is panned",
          "[ui][export]") {
  ExportRig rig;
  rig.open();
  rig.harness().press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(rig.dialog()));
  const auto asked = [&rig] {
    return rig.dialog().property("sourceRevision").toInt();
  };
  const int before = asked();
  rig.chart().zoomAt(0.5, 0.5);
  rig.chart().panBy(0.1);
  rig.series().setVisible(predicted, false);
  CHECK(asked() == before);
}

// The list never rests on a disabled row, where the keyboard could not leave
// it: another format stands in while the wanted one is refused.
TEST_CASE("A chosen format that is refused gives way, and comes back",
          "[ui][export]") {
  ExportRig rig;
  rig.series().setVisible(predicted, false);
  rig.open();
  rig.harness().click(rig.format(imeds));
  REQUIRE(rig.chosen_format() == imeds);
  rig.choose("seriesControl", 1);
  CHECK(rig.chosen_format() == csv);
  rig.choose("seriesControl", 0);
  CHECK(rig.chosen_format() == imeds);
}

TEST_CASE("With every series hidden no format can be chosen until All is",
          "[ui][export]") {
  ExportRig rig;
  rig.series().setVisible(observed, false);
  rig.series().setVisible(predicted, false);
  rig.open();
  for (const FormatRow row : {csv, imeds, station_netcdf, png, pdf}) {
    CHECK_FALSE(rig.format(row).isEnabled());
    CHECK(
        rig.caption(row).startsWith(QStringLiteral("Every series is hidden.")));
  }
  CHECK_FALSE(rig.item("exportButton").isEnabled());
  rig.choose("seriesControl", 1);
  CHECK(rig.format(csv).isEnabled());
  CHECK(rig.item("exportButton").isEnabled());
}

// An image is of what is shown: the dialog says so, and gives the data's
// choices back.
TEST_CASE("An image has no choice of series and range", "[ui][export]") {
  ExportRig rig;
  rig.open();
  rig.choose("seriesControl", 1);
  const auto choice = [&rig](const char* name) {
    return rig.item(name).property("currentIndex").toInt();
  };
  rig.harness().click(rig.format(png));
  REQUIRE(rig.chosen_format() == png);
  for (const char* const name : {"seriesControl", "rangeControl"}) {
    INFO(name);
    CHECK_FALSE(rig.item(name).isEnabled());
  }
  CHECK(choice("seriesControl") == 0);  // Shown
  CHECK(choice("rangeControl") == 1);   // Visible window
  rig.harness().click(rig.format(csv));
  CHECK(rig.item("seriesControl").isEnabled());
  CHECK(choice("seriesControl") == 1);
  CHECK(choice("rangeControl") == 0);
}

TEST_CASE("An image refused leaves the choice of series", "[ui][export]") {
  ExportRig rig;
  rig.open();
  rig.harness().click(rig.format(png));
  REQUIRE(rig.chosen_format() == png);
  rig.series().setVisible(observed, false);
  rig.series().setVisible(predicted, false);
  CHECK_FALSE(rig.item("exportButton").isEnabled());
  REQUIRE(rig.item("seriesControl").isEnabled());
  rig.choose("seriesControl", 1);
  CHECK(rig.chosen_format() == csv);
  CHECK(rig.item("exportButton").isEnabled());
  rig.series().setVisible(observed, true);
  CHECK(rig.chosen_format() == png);
}

// The first station of a file can be without a row: a chart with a series and
// no time axis.
TEST_CASE("A chart without data offers no image", "[ui][export]") {
  namespace chart = mov::test::chart;
  ExportRig rig;
  rig.chart().set_content(chart::content_of({chart::chart_series(
                              {.count = 0}, chart::station("8729840"))}),
                          mov::app::Reset{});
  REQUIRE_FALSE(rig.chart().viewport().has_value());
  rig.open();
  for (const FormatRow row : {png, pdf}) {
    CHECK_FALSE(rig.format(row).isEnabled());
    CHECK(rig.caption(row).contains(QStringLiteral("no data")));
  }
}

TEST_CASE("An image's file is one", "[ui][export]") {
  ExportRig rig;
  rig.open();
  const FormatRow row = GENERATE(png, pdf);
  rig.harness().click(rig.format(row));
  rig.harness().click(rig.item("exportButton"));
  REQUIRE(wait_until_closed(rig.dialog()));
  const std::filesystem::path file = rig.dir.path() / "chart";
  rig.saver().saveTo(
      QUrl::fromLocalFile(QString::fromStdU16String(file.u16string())));
  REQUIRE(drive_until([&] { return not rig.saver().busy(); },
                      std::chrono::seconds{30}));
  const std::string bytes = read_bytes(file);
  CHECK(bytes.starts_with(row == png ? "\x89PNG\r\n" : "%PDF-1."));
}

TEST_CASE("The export dialog fits the narrowest window", "[ui][export]") {
  ExportRig rig{ShellWindow::narrowest};
  // IMEDS is refused, in its longest words for one gauge.
  GlobalPool pool{1};
  const bool saving = GENERATE(false, true);
  CAPTURE(saving);
  if (saving) {
    pool.hold(1);
    start_export(rig, rig.dir.path() / "a.csv");
  }
  rig.open();
  static_cast<void>(rig.format(csv));  // the rows are laid out
  const QQuickItem& choices = rig.item("exportChoices");
  CAPTURE(rig.dialog().property("height").toDouble(),
          choices.property("contentHeight").toDouble(), choices.height());
  // Nothing to scroll.
  CHECK_FALSE(choices.property("interactive").toBool());
  CHECK(rig.dialog().property("height").toDouble() <=
        rig.harness().window().height() - 48.0);
  for (const char* const name :
       {"formatList", "seriesControl", "rangeControl"}) {
    INFO(name);
    CHECK(inside(rig.item(name), rig.item("exportBody")));
    CHECK(bottom_of(rig.item(name)) < footer_top(rig));
  }
}

TEST_CASE("The export dialog scrolls its choices when they are too long",
          "[ui][export]") {
  ExportRig rig{ShellWindow::narrowest};
  // As a longer refusal does, or one more row.
  rig.harness().window().setHeight(520);
  // An export under way.
  GlobalPool pool{1};
  pool.hold(1);
  start_export(rig, rig.dir.path() / "a.csv");
  rig.open();
  static_cast<void>(rig.format(csv));
  const QQuickItem& window = *rig.harness().window().contentItem();
  const QQuickItem& choices = rig.item("exportChoices");
  CAPTURE(rig.dialog().property("height").toDouble(),
          choices.property("contentHeight").toDouble(), choices.height());
  CHECK(inside(*item_in(*part(rig.dialog(), "contentItem"), "closeButton"),
               window));
  CHECK(inside(rig.item("exportButton"), window));
  CHECK(inside(rig.item("exportButton"), *part(rig.dialog(), "background")));
  // The export under way and its Cancel are under the choices, above the
  // footer.
  for (const char* const name : {"savingRow", "cancelExportButton"}) {
    INFO(name);
    CHECK(rig.item(name).mapToScene(QPointF{}).y() >= bottom_of(choices));
    CHECK(bottom_of(rig.item(name)) < footer_top(rig));
  }
  // What does not fit scrolls, with the keyboard's focus too.
  REQUIRE(choices.property("interactive").toBool());
  rig.item("rangeControl").forceActiveFocus(Qt::TabFocusReason);
  CHECK(inside(rig.item("rangeControl"), choices));
  rig.item("formatList").forceActiveFocus(Qt::TabFocusReason);
  CHECK(inside(rig.format(csv), choices));
}

// ---- The comparison ----

/// The dialog with a comparison beside the gauge's chart, as the Shell gives
/// it.
struct CompareExportRig : ExportRig {
  /// Compares `station` and waits for its data, or for its failure.
  void compare(const mov::view::StationRef& station) {
    mov::app::CompareSet& set = shell.state().compare().set();
    set.add(station);
    const auto slot = must(set.slot_of(station));
    const auto id = must(set.members()[slot.index()]).id;
    REQUIRE(drive_until(
        [&] {
          const auto* const state = shell.state().compare().data().state(id);
          return state != nullptr and
                 not std::holds_alternative<mov::app::Waiting>(*state) and
                 not mov::app::can_cancel(*state);
        },
        std::chrono::seconds{30}));
  }
  [[nodiscard]] static mov::view::StationRef gauge(const char* id) {
    using mov::core::provider::Coops;
    return mov::view::CatalogRef<Coops>{.id = providers::station<Coops>(id)};
  }
  [[nodiscard]] QString subtitle() const {
    return dialog().property("subtitle").toString();
  }
  [[nodiscard]] QStringList left_out() const {
    return dialog().property("leftOut").toStringList();
  }
};

TEST_CASE("With a comparison the export dialog asks which of the two",
          "[ui][export][compare]") {
  CompareExportRig rig;
  rig.compare(CompareExportRig::gauge("8729840"));
  // It opens on what the user looks at.
  const bool comparing = GENERATE(false, true);
  CAPTURE(comparing);
  rig.shell.state().comparePanel()->setComparing(comparing);
  rig.open();
  CHECK(rig.item("scopeControl").isVisible());
  // One station's name either way; several are counted.
  CHECK(rig.subtitle() == QStringLiteral("Pensacola"));
  // Two series of one station fit no IMEDS file; the comparison has one.
  CHECK(rig.format(imeds).isEnabled() == comparing);
  rig.choose("scopeControl", comparing ? 0 : 1);
  CHECK(rig.format(imeds).isEnabled() != comparing);

  if (comparing) {
    rig.choose("scopeControl", 1);
  }
  const QByteArray csv = rig.written("compare.csv");
  CHECK(csv.contains("8729840,Pensacola"));
  CHECK_FALSE(csv.contains("water_level_prediction"));
}

TEST_CASE("The export dialog keeps its scope as a chart comes and goes",
          "[ui][export][compare]") {
  CompareExportRig rig;
  rig.shell.state().stationLayers()->install<mov::core::provider::Coops>(
      four_coops_layer());
  rig.compare(CompareExportRig::gauge("8729840"));
  const auto scope = [&rig] {
    return rig.dialog().property("scope").value<mov::app::Export::Scope>();
  };
  using enum mov::app::Export::Scope;
  // Another station is on its way.
  GlobalPool pool{1};
  pool.hold(1);
  REQUIRE(drive_until([&] { return pool.holding() == 1; }, patience));
  rig.shell.state().selection()->select(CompareExportRig::gauge("8729108"));
  REQUIRE_FALSE(rig.shell.state().details()->has_chart());

  SECTION("in the station's card it is the station, and says that it loads") {
    rig.open();
    CHECK(scope() == Station);
    CHECK(rig.item("scopeControl").isVisible());
    CHECK_FALSE(rig.item("exportButton").isEnabled());
    CHECK(rig.caption(csv).contains(QStringLiteral("still loading")));
    pool.release();
    REQUIRE(drive_until(
        [&] { return rig.shell.state().details()->has_chart(); }, patience));
    CHECK(scope() == Station);
    CHECK(rig.format(csv).isEnabled());
  }
  SECTION("in compare it is the comparison, also once the station is there") {
    rig.shell.state().comparePanel()->setComparing(true);
    rig.open();
    CHECK(scope() == Compare);
    CHECK(rig.item("scopeControl").isVisible());
    pool.release();
    REQUIRE(drive_until(
        [&] { return rig.shell.state().details()->has_chart(); }, patience));
    CHECK(scope() == Compare);
    // And once the comparison is gone, which is the user's to leave.
    mov::app::CompareSet& set = rig.shell.state().compare().set();
    set.remove(must(set.members()[0]).id);
    CHECK(scope() == Compare);
    CHECK_FALSE(rig.item("exportButton").isEnabled());
    REQUIRE(rig.item("scopeControl").isVisible());
    rig.choose("scopeControl", 0);
    CHECK(scope() == Station);
    CHECK(rig.format(csv).isEnabled());
  }
}

TEST_CASE("The export dialog without a station is about the comparison",
          "[ui][export][compare]") {
  CompareExportRig rig;
  rig.compare(CompareExportRig::gauge("8729840"));
  rig.shell.state().selection()->clear();
  REQUIRE(
      QMetaObject::invokeMethod(command(rig.shell, "exportData"), "trigger"));
  REQUIRE(wait_until_opened(rig.dialog()));
  CHECK(rig.dialog().property("scope").value<mov::app::Export::Scope>() ==
        mov::app::Export::Scope::Compare);
  CHECK_FALSE(rig.item("scopeControl").isVisible());
  CHECK(rig.format(csv).isEnabled());
}

TEST_CASE("The export dialog names the stations that a file would not have",
          "[ui][export][compare]") {
  CompareExportRig rig;
  rig.compare(CompareExportRig::gauge("8729840"));
  rig.shell.state().comparePanel()->setComparing(true);
  rig.open();
  CHECK(rig.left_out().isEmpty());
  CHECK_FALSE(rig.item("leftOutList").isVisible());
  const Announcements announcements;
  // One that its catalog does not list joins while the dialog is open: the
  // chart does not change, the list does.
  rig.compare(CompareExportRig::gauge("9999999"));
  const QStringList lines = rig.left_out();
  REQUIRE(lines.size() == 1);
  CHECK(lines.front().contains(QStringLiteral("9999999")));
  CHECK(rig.subtitle() == QStringLiteral("2 stations"));
  CHECK(rig.item("leftOutList").isVisible());
  const auto shown = rig.item("leftOutList").childItems();
  CHECK(std::ranges::any_of(shown, [&](const QQuickItem* line) {
    return line->isVisible() and line->property("text") == lines.front();
  }));
  CHECK(rig.item("exportButton").isEnabled());
  // Under a heading, so that nobody takes it for something that has happened.
  CHECK_FALSE(lines.front().contains(QStringLiteral("not exported")));
  const std::string tree = rig.harness().accessibility_tree().toStdString();
  INFO(tree);
  CHECK(
      tree.contains("    Grouping \"Not in this file\"\n"
                    "      StaticText \"B 9999999: "));
  // Said when it came, and again with the button.
  // The compare panel tells of its stations by itself.
  std::vector<Announcements::Heard> about_the_file;
  std::ranges::copy_if(announcements.heard(),
                       std::back_inserter(about_the_file),
                       [](const Announcements::Heard& said) {
                         return said.message.contains(QStringLiteral("file"));
                       });
  REQUIRE(about_the_file.size() == 1);
  CHECK(about_the_file[0].message ==
        QStringLiteral("1 station is not in this file"));
  CHECK(about_the_file[0].politeness ==
        QAccessible::AnnouncementPoliteness::Polite);
  CHECK(QAccessible::queryAccessibleInterface(&rig.item("exportButton"))
            ->text(QAccessible::Description) ==
        QStringLiteral("1 station is not in this file"));
  // The station's own file leaves nothing out.
  rig.choose("scopeControl", 0);
  CHECK(rig.left_out().isEmpty());
}

TEST_CASE("The export dialog names the stations with predictions alone",
          "[ui][export][compare]") {
  CompareExportRig rig;
  rig.shell.state().stationLayers()->install<mov::core::provider::Coops>(
      four_coops_layer());
  rig.compare(CompareExportRig::gauge("8729840"));
  rig.compare(CompareExportRig::gauge("8729108"));
  rig.shell.state().comparePanel()->setComparing(true);
  rig.open();
  const QQuickItem& label = rig.item("standInsLabel");
  CHECK(label.isVisible());
  CHECK(label.property("text").toString() ==
        QStringLiteral("Predicted, not observed: B Panama City"));
  CHECK(rig.left_out().isEmpty());
  // An IMEDS file does not have them.
  rig.harness().click(rig.format(imeds));
  CHECK_FALSE(label.isVisible());
  CHECK(rig.left_out() ==
        QStringList{QStringLiteral("B Panama City: only predictions")});
}

TEST_CASE("The export dialog names the choices by what they are of",
          "[ui][export][compare]") {
  CompareExportRig rig;
  rig.compare(CompareExportRig::gauge("8729840"));
  rig.open();
  // As they stand on the control.
  const auto labels = [&rig] {
    QStringList shown;
    for (const QQuickItem* const segment :
         container_items(rig.item("seriesControl"))) {
      if (segment->isVisible() and segment->width() > 0.0 and
          inside(*segment, rig.item("seriesControl"))) {
        shown.push_back(segment->property("text").toString());
      }
    }
    return shown;
  };
  CHECK(labels() ==
        QStringList{QStringLiteral("Shown"), QStringLiteral("All")});
  rig.choose("scopeControl", 1);
  CHECK(labels() == QStringList{QStringLiteral("As shown"),
                                QStringLiteral("Everything fetched")});
  CHECK(rig.caption(png).contains(QStringLiteral("overlaid")));
  CHECK(rig.caption(pdf).contains(QStringLiteral("overlaid")));
  // Only the expanded chart stacks, and only while it is open.
  auto& expanded = *rig.shell.state().comparePanel()->chart()->expanded();
  expanded.setStacked(true);
  CHECK(rig.caption(png).contains(QStringLiteral("overlaid")));
  expanded.setActive(true);
  CHECK(rig.caption(png).contains(QStringLiteral("stacked")));
}

TEST_CASE("The export dialog without a comparison asks nothing of it",
          "[ui][export][compare]") {
  ExportRig rig;
  rig.open();
  CHECK_FALSE(rig.item("scopeControl").isVisible());
}

// ---- Export ----

TEST_CASE("Export asks for a file of the chosen format and closes",
          "[ui][export]") {
  struct Case {
    FormatRow row;
    const char* suffix;
  };
  for (const Case& c : {Case{.row = csv, .suffix = ".csv"},
                        Case{.row = imeds, .suffix = ".imeds"},
                        Case{.row = station_netcdf, .suffix = ".nc"},
                        Case{.row = png, .suffix = ".png"},
                        Case{.row = pdf, .suffix = ".pdf"}}) {
    DYNAMIC_SECTION(c.suffix) {
      ExportRig rig;
      rig.series().setVisible(predicted, false);
      rig.open();
      rig.harness().click(rig.format(c.row));
      rig.harness().click(rig.item("exportButton"));
      REQUIRE(wait_until_closed(rig.dialog()));
      CHECK(rig.shell.counter("saveFileRequests") == 1);
      CHECK(rig.asked_file().isLocalFile());
      CHECK(rig.asked_file().path().endsWith(QLatin1String{c.suffix}));
      // The dialog's filter is the same suffix: macOS and Windows add it to a
      // name typed without one.
      CHECK(rig.asked_filter().endsWith(
          QStringLiteral("(*%1)").arg(QLatin1String{c.suffix})));
      CHECK(rig.item("downloadDataButton").hasActiveFocus());
    }
  }
}

TEST_CASE("The series chosen are what is written", "[ui][export]") {
  ExportRig rig;
  rig.open();
  const QByteArray shown = rig.written("shown.csv");
  CHECK(shown.contains("water_level"));
  CHECK_FALSE(shown.contains("difference"));

  rig.open();
  rig.choose("seriesControl", 1);
  const QByteArray all = rig.written("all.csv");
  // The hidden residual, by its quantity's name.
  CHECK(all.contains("difference"));
  CHECK(all.count('\n') > shown.count('\n'));
}

TEST_CASE("The time range chosen is what is written", "[ui][export]") {
  ExportRig rig;
  // The window, 60 minutes at its narrowest, starts 9 minutes after the first
  // of the three samples, which are 6 minutes apart: only the last is in it.
  rig.chart().zoomAt(0.0, 0.001);
  rig.chart().panToStart();
  rig.chart().panBy(0.15);
  // The header, then a line per sample of the two shown series.
  rig.open();
  CHECK(rig.written("whole.csv").count('\n') == 1 + 3 * 2);
  rig.open();
  rig.choose("rangeControl", 1);
  CHECK(rig.written("window.csv").count('\n') == 1 + 1 * 2);
}

TEST_CASE("The next export starts from the last one's choices",
          "[ui][export]") {
  ExportRig rig;
  rig.open();
  rig.harness().click(rig.format(station_netcdf));
  rig.choose("seriesControl", 1);
  rig.choose("rangeControl", 1);
  rig.harness().click(rig.item("exportButton"));
  REQUIRE(wait_until_closed(rig.dialog()));
  rig.saver().dropProposal();
  rig.open();
  CHECK(rig.chosen_format() == station_netcdf);
  CHECK(rig.item("seriesControl").property("currentIndex").toInt() == 1);
  CHECK(rig.item("rangeControl").property("currentIndex").toInt() == 1);
}

// ---- While a file is written ----

TEST_CASE("The dialog cancels the export under way", "[ui][export]") {
  ExportRig rig;
  GlobalPool pool{1};
  pool.hold(1);
  const std::filesystem::path file = rig.dir.path() / "a.csv";
  start_export(rig, file);
  CHECK(rig.item("downloadDataButton").isEnabled());
  rig.open();
  const QQuickItem& saving = rig.item("savingRow");
  CHECK(saving.isVisible());
  CHECK_FALSE(rig.item("exportButton").isEnabled());
  // Its bar and its button, to screen readers.
  const std::string tree = rig.harness().accessibility_tree().toStdString();
  INFO(tree);
  CHECK(
      tree.contains("    ProgressBar \"Exporting…\"\n"
                    "    Button \"Cancel export\"\n"));

  rig.harness().click(rig.item("cancelExportButton"));
  // A second press would do nothing.
  CHECK_FALSE(rig.item("cancelExportButton").isEnabled());
  pool.release();
  REQUIRE(drive_until([&] { return not rig.saver().busy(); }, patience));
  CHECK_FALSE(std::filesystem::exists(file));
  CHECK_FALSE(saving.isVisible());
  CHECK(is_open(rig.dialog()));
  CHECK(rig.item("exportButton").isEnabled());
  // The button that had the focus is gone.
  CHECK(rig.format(csv).hasActiveFocus());
}

// The toast's Cancel, and the end of the session: the dialog says what the
// toast says, whichever came first.
TEST_CASE("The dialog follows a cancel made elsewhere", "[ui][export]") {
  ExportRig rig;
  GlobalPool pool{1};
  pool.hold(1);
  start_export(rig, rig.dir.path() / "a.csv");
  const auto bar = [&rig] {
    return rig.harness().accessibility_tree().contains(
        QStringLiteral("    ProgressBar \"Cancelling…\"\n"
                       "    Button \"Cancel export\" disabled\n"));
  };
  SECTION("while it is open") {
    rig.open();
    CHECK_FALSE(bar());
    rig.saver().cancel();
    CHECK(bar());
  }
  SECTION("before it is opened") {
    rig.saver().cancel();
    rig.open();
    CHECK(bar());
  }
}

TEST_CASE("Closing the dialog cancels nothing", "[ui][export]") {
  ExportRig rig;
  GlobalPool pool{1};
  pool.hold(1);
  start_export(rig, rig.dir.path() / "a.csv");
  rig.open();
  rig.harness().press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(rig.dialog()));
  CHECK(rig.saver().saving());
}

TEST_CASE("The next export under way can be cancelled after a cancelled one",
          "[ui][export]") {
  ExportRig rig;
  for (const char* const name : {"a.csv", "b.csv"}) {
    INFO(name);
    GlobalPool pool{1};
    pool.hold(1);
    start_export(rig, rig.dir.path() / name);
    if (not is_open(rig.dialog())) {
      rig.open();
    }
    REQUIRE(rig.item("cancelExportButton").isEnabled());
    rig.harness().click(rig.item("cancelExportButton"));
    pool.release();
    REQUIRE(drive_until([&] { return not rig.saver().busy(); }, patience));
  }
}

TEST_CASE("An export under way can be cancelled after its station is closed",
          "[ui][export]") {
  ExportRig rig;
  GlobalPool pool{1};
  pool.hold(1);
  start_export(rig, rig.dir.path() / "a.csv");
  rig.shell.state().selection()->clear();
  REQUIRE(command(rig.shell, "exportData")->property("enabled").toBool());
  REQUIRE(
      QMetaObject::invokeMethod(command(rig.shell, "exportData"), "trigger"));
  REQUIRE(wait_until_opened(rig.dialog()));
  CHECK(rig.item("cancelExportButton").isEnabled());
}

// ---- Quitting while a file is written (QuitDialog; decision 129) ----

namespace {

/// An export under way, and the main window asked to close over it.
struct QuitRig : ExportRig {
  explicit QuitRig(
      const std::filesystem::path& name = "a.csv",
      mov::app::Export::Format format = mov::app::Export::Format::Csv)
      : file{dir.path() / name} {
    pool.hold(1);
    // One series, which every format holds.
    series().setVisible(predicted, false);
    start_export(*this, file, format);
  }

  [[nodiscard]] mov::app::QuitGuard& guard() {
    return *shell.state().quitGuard();
  }
  [[nodiscard]] QObject& question() {
    return *popup_named(harness(), "quitDialog");
  }
  void ask() {
    REQUIRE_FALSE(guard().requestQuit());
    REQUIRE(wait_until_opened(question()));
  }
  void finish() {
    pool.release();
    REQUIRE(drive_until([this] { return not saver().busy(); },
                        std::chrono::seconds{30}));
  }
  [[nodiscard]] int quits() const { return shell.counter("quits"); }

  std::filesystem::path file;
  GlobalPool pool{1};
};

}  // namespace

TEST_CASE("The quit question's accessibility tree and focus",
          "[ui][export][quit]") {
  QuitRig rig;
  rig.ask();
  const std::string tree = rig.harness().accessibility_tree().toStdString();
  INFO(tree);
  CHECK(tree.contains(
      "  Dialog \"An export is still being saved. Quit anyway?\" focused\n"
      "    Button \"Close\"\n"
      "    StaticText \"Quitting cancels the export under way: nothing is "
      "written, and a file it was to replace stays as it was.\"\n"
      "    Button \"Quit\"\n"
      "    Button \"Keep saving\" focused\n"));
  CHECK(tab_through(rig.harness(), 3) ==
        QStringList{QStringLiteral("Close"), QStringLiteral("Quit"),
                    QStringLiteral("Keep saving")});
}

TEST_CASE("Keep saving, Enter and Escape keep the app and the export",
          "[ui][export][quit]") {
  QuitRig rig;
  rig.ask();
  SECTION("Keep saving") { rig.harness().click(rig.item("keepSavingButton")); }
  SECTION("Enter") {
    rig.harness().press_key(Qt::Key_Return);
    CHECK(wait_until_closed(rig.question()));
  }
  SECTION("Escape") {
    rig.harness().press_key(Qt::Key_Escape);
    CHECK(wait_until_closed(rig.question()));
  }
  SECTION("Close") {
    rig.harness().click(
        *item_in(*part(rig.question(), "contentItem"), "closeButton"));
  }
  REQUIRE(wait_until_closed(rig.question()));
  CHECK_FALSE(rig.guard().asking());
  CHECK(rig.saver().saving());
  rig.finish();
  CHECK(std::filesystem::exists(rig.file));
  CHECK(rig.quits() == 0);
}

TEST_CASE("Quit cancels the export and quits", "[ui][export][quit]") {
  QuitRig rig;
  rig.ask();
  rig.harness().click(rig.item("quitAnywayButton"));
  CHECK(rig.quits() == 1);
  CHECK(rig.guard().requestQuit());
  REQUIRE(wait_until_closed(rig.question()));
  rig.finish();
  CHECK_FALSE(std::filesystem::exists(rig.file));
  CHECK(rig.quits() == 1);
}

TEST_CASE("An export that ends answers the quit question",
          "[ui][export][quit]") {
  SECTION("saved: the app quits") {
    QuitRig rig;
    rig.ask();
    rig.finish();
    CHECK(rig.quits() == 1);
    CHECK(std::filesystem::exists(rig.file));
    REQUIRE(wait_until_closed(rig.question()));
  }
  // An IMEDS file has no station ids, which its writer always remarks on.
  SECTION("saved with a remark: the app stays, for its toast to be read") {
    QuitRig rig{"a.imeds", mov::app::Export::Format::Imeds};
    rig.ask();
    rig.finish();
    CHECK(rig.quits() == 0);
    CHECK(std::filesystem::exists(rig.file));
    REQUIRE(wait_until_closed(rig.question()));
    CHECK(rig.shell.state().notifications()->rowCount({}) == 1);
  }
  SECTION("failed: the app stays, and the toast says why") {
    QuitRig rig{std::filesystem::path{"gone"} / "a.csv"};
    rig.ask();
    rig.finish();
    CHECK(rig.quits() == 0);
    REQUIRE(wait_until_closed(rig.question()));
    const auto& toasts = *rig.shell.state().notifications();
    REQUIRE(toasts.rowCount({}) == 1);
    CHECK(
        toasts.data(toasts.index(0), mov::app::NotificationListModel::KindRole)
            .value<mov::app::Toast::Kind>() == mov::app::Toast::Kind::error);
  }
}

TEST_CASE("The quit question opens above the export dialog, which stays",
          "[ui][export][quit]") {
  QuitRig rig;
  rig.open();
  rig.ask();
  rig.harness().press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(rig.question()));
  CHECK(is_open(rig.dialog()));
  CHECK(rig.saver().saving());
}

TEST_CASE("The quit question opens above the expanded chart, which stays",
          "[ui][export][quit]") {
  QuitRig rig;
  const QObject& expanded = *popup_named(rig.harness(), "expandedChart");
  open_from_keyboard(rig.harness(), rig.item("expandButton"), expanded);
  const mov::app::ChartSurface& surface = *rig.chart().expanded();
  const auto keyed = [&surface] { return surface.cursor().keyed; };
  rig.harness().press_key(Qt::Key_Right);
  REQUIRE(drive_until(keyed, patience));
  rig.ask();
  CHECK(rig.item("keepSavingButton").hasActiveFocus());
  const bool escape = GENERATE(true, false);
  CAPTURE(escape);
  // Escape is the question's, whatever the chart under it would do with it.
  if (escape) {
    rig.harness().press_key(Qt::Key_Escape);
  } else {
    rig.harness().click(rig.item("keepSavingButton"));
  }
  REQUIRE(wait_until_closed(rig.question()));
  CHECK(is_open(expanded));
  CHECK(rig.saver().saving());
  CHECK(keyed());
  CHECK(rig.item("expandedChartView").hasActiveFocus());
  CHECK(focus_ring_shown(rig.item("expandedChartView")));
}

TEST_CASE("The quit question keeps the focus as the chart under it closes",
          "[ui][export][quit]") {
  QuitRig rig;
  const QObject& expanded = *popup_named(rig.harness(), "expandedChart");
  open_from_keyboard(rig.harness(), rig.item("expandButton"), expanded);
  rig.ask();
  rig.shell.state().selection()->clear();
  REQUIRE(wait_until_closed(expanded));
  CHECK(is_open(rig.question()));
  CHECK(rig.item("keepSavingButton").hasActiveFocus());
  rig.harness().press_key(Qt::Key_Escape);
  REQUIRE(wait_until_closed(rig.question()));
  CHECK(rig.item("fallback").hasActiveFocus());
}

// The button that had the focus went with the export, while the question was
// open.
TEST_CASE("The focus goes to the formats when the question outlives the export",
          "[ui][export][quit]") {
  QuitRig rig{std::filesystem::path{"gone"} / "a.csv"};
  rig.open();
  tab_to(rig.harness(), rig.item("cancelExportButton"));
  rig.ask();
  rig.finish();
  REQUIRE(wait_until_closed(rig.question()));
  CHECK(is_open(rig.dialog()));
  CHECK(rig.format(csv).hasActiveFocus());
}

namespace {

/// What Qt's platform plugins call when the session ends, and on macOS at every
/// quit.
void commit_data() {
  auto* const application = dynamic_cast<QGuiApplicationPrivate*>(
      QObjectPrivate::get(QCoreApplication::instance()));
  REQUIRE(application != nullptr);
  application->commitData();
}

/// The composition's answer to that, with `ends` for whether the session does.
void session_ends_as(
    QuitRig& rig, bool ends,
    mov::ui::AfterCommit after = mov::ui::AfterCommit::closes_windows) {
  REQUIRE(QObject::disconnect(qGuiApp, &QGuiApplication::commitDataRequest,
                              &rig.guard(), nullptr));
  mov::ui::tell_login_end(
      *qGuiApp, rig.guard(), [ends] { return ends; }, after);
}

}  // namespace

TEST_CASE("The end of the session cancels the export and asks nothing",
          "[ui][export][quit]") {
  QuitRig rig;
#ifdef Q_OS_MACOS
  // Only the system's quit event tells that the session ends, and here is none.
  CHECK_FALSE(mov::ui::quit_ends_session());
  session_ends_as(rig, true);
#endif
  commit_data();
  CHECK_FALSE(rig.saver().saving());
  CHECK(rig.guard().requestQuit());
  CHECK_FALSE(rig.guard().asking());
  rig.finish();
  CHECK_FALSE(std::filesystem::exists(rig.file));
  CHECK(rig.quits() == 0);
}

// As on macOS at a quit that is the user's own.
TEST_CASE(
    "A quit that does not end the session leaves the export to the "
    "question",
    "[ui][export][quit]") {
  QuitRig rig;
  session_ends_as(rig, false);
  commit_data();
  CHECK(rig.saver().saving());
  CHECK_FALSE(rig.guard().requestQuit());
}

// A session manager can also only ask what there is to save, and another
// application can refuse to go.
TEST_CASE("The user's next step ends the end of the session",
          "[ui][export][quit]") {
  QuitRig rig;
  session_ends_as(rig, true);
  app::add_table(*rig.shell.state().projectLayers(), app::run_table(),
                 QStringLiteral("run.nc"));
  commit_data();
  CHECK(rig.guard().loginEnding());
  CHECK(rig.guard().requestQuit());
  QQuickWindow& window = rig.harness().window();
  SECTION("a key") {
    rig.harness().press_key(Qt::Key_A);
    CHECK_FALSE(rig.guard().loginEnding());
  }
  SECTION("the pointer, on its way to the close button") {
    QMouseEvent move{QEvent::MouseMove, QPointF{5, 5}, QPointF{5, 5},
                     Qt::NoButton,      Qt::NoButton,  Qt::NoModifier};
    QCoreApplication::sendEvent(&window, &move);
    CHECK_FALSE(rig.guard().loginEnding());
  }
  SECTION("another window's place") {
    QFocusEvent focus{QEvent::FocusIn, Qt::ActiveWindowFocusReason};
    QCoreApplication::sendEvent(&window, &focus);
    CHECK_FALSE(rig.guard().loginEnding());
  }
  CHECK_FALSE(rig.guard().requestQuit());
  // And the next end of a session is one again.
  commit_data();
  CHECK(rig.guard().requestQuit());
}

// As on Windows, where no window is closed first.
TEST_CASE("Where the end of the session ends the process, a save quits",
          "[ui][export][quit]") {
  QuitRig rig;
  session_ends_as(rig, true, mov::ui::AfterCommit::ends_process);
  app::add_table(*rig.shell.state().projectLayers(), app::run_table(),
                 QStringLiteral("run.nc"));
  mov::app::Sessions& sessions = rig.shell.state().sessions();
  const auto path = rig.dir.path() / "ivan.movs";
  const bool saves = GENERATE(true, false);
  CAPTURE(saves);
  if (saves) {
    REQUIRE(sessions.save_as(path) == mov::app::Sessions::SaveStart::started);
  }
  commit_data();
  CHECK(rig.quits() == 0);
  rig.finish();
  REQUIRE(drive_until([&] { return not sessions.saving(); },
                      std::chrono::seconds{30}));
  CHECK(rig.quits() == (saves ? 1 : 0));
  CHECK(std::filesystem::exists(path) == saves);
}

// The codes as Apple's AERegistry.h has them (kAEQuitAll, ...).
TEST_CASE("Only a known reason to end the session ends it",
          "[ui][export][quit]") {
  const auto ends = [](std::string_view four) {
    return mov::ui::ends_session(std::ranges::fold_left(
        four, std::uint32_t{0}, [](std::uint32_t so_far, char c) {
          return (so_far << 8U) | static_cast<unsigned char>(c);
        }));
  };
  // Shutdown, restart and log out, and the forms that ask the user first.
  for (const std::string_view reason :
       {"shut", "rest", "rlgo", "rsdn", "rrst", "logo"}) {
    INFO(reason);
    CHECK(ends(reason));
  }
  // Every application is asked to quit; a reason nobody knows.
  CHECK(not ends("quia"));
  CHECK(not ends("what"));
  // A code that cannot be read, and none.
  CHECK(not mov::ui::ends_session(0));
  CHECK(not mov::ui::ends_session(std::nullopt));
}

// ---- The save dialog ----

namespace {

/// Qt's own save dialog, opened by an export of the chart.
struct SaveRig : ExportRig {
  SaveRig() {
    // Qt's dialog is Qt's: its labels are not our plain ones.
    harness().expect_non_plain_text();
    REQUIRE(shell.shell().setProperty("withSaveDialog", true));
    // The next file is proposed beside the last one: in `dir`, not in the
    // user's documents.
    start_export(*this, dir.path() / "first.csv");
    finish();
  }

  void finish() {
    REQUIRE(drive_until([this] { return not saver().busy(); },
                        std::chrono::seconds{30}));
  }

  /// Exports the chart as CSV, up to the save dialog.
  void export_csv() {
    open();
    harness().click(item("exportButton"));
    REQUIRE(drive_until([&] { return saving(); }, patience));
  }
  [[nodiscard]] QObject& save_dialog() {
    return *popup_named(harness(), "exportFileDialog");
  }
  [[nodiscard]] bool saving() {
    return save_dialog().property("visible").toBool();
  }
  /// An item of Qt's dialog.
  [[nodiscard]] QQuickItem& qt_item(const char* name) {
    auto* const found =
        harness().window().findChild<QQuickItem*>(QString::fromLatin1(name));
    INFO(name);
    REQUIRE(found != nullptr);
    return *found;
  }
  /// Types `name` over the proposed one, then presses Save.
  void save_as(const QString& name) {
    QQuickItem& field = qt_item("fileNameTextField");
    REQUIRE(field.setProperty("text", name));
    REQUIRE(QMetaObject::invokeMethod(&field, "textEdited"));
    REQUIRE(QMetaObject::invokeMethod(&field, "editingFinished"));
    press("Save");
  }
  /// Presses the first visible button of Qt's dialogs that says `text`.
  void press(const char* text) {
    const QList<QQuickItem*> items =
        harness().window().findChildren<QQuickItem*>();
    const auto found = std::ranges::find_if(items, [&](QQuickItem* item) {
      return item->inherits("QQuickAbstractButton") and item->isVisible() and
             item->property("text").toString().remove(u'&') ==
                 QLatin1String{text};
    });
    INFO("button " << text);
    REQUIRE(found != items.end());
    REQUIRE(QMetaObject::invokeMethod(*found, "click"));
  }
  /// Qt's question before it replaces a file; empty when it asks none.
  [[nodiscard]] QString question() {
    const auto* const dialog = harness().window().findChild<QObject*>(
        QStringLiteral("confirmationDialog"));
    if (dialog == nullptr or not dialog->property("visible").toBool()) {
      return {};
    }
    const auto labels = part(*dialog, "contentItem")->childItems();
    REQUIRE_FALSE(labels.isEmpty());
    return labels.front()->property("text").toString();
  }
};

void write_file(const std::filesystem::path& path, const QByteArray& text) {
  QFile file{path};
  REQUIRE(file.open(QIODevice::WriteOnly));
  REQUIRE(file.write(text) == text.size());
}

}  // namespace

TEST_CASE("Dismissing the save dialog writes nothing", "[ui][export][save]") {
  SaveRig rig;
  const int toasts = rig.shell.state().notifications()->rowCount({});
  rig.export_csv();
  rig.press("Cancel");
  REQUIRE(drive_until([&] { return not rig.saving(); }, patience));
  CHECK_FALSE(rig.saver().busy());
  // Qt's dialog is a window of its own here, which a platform's window manager
  // would leave for this one.
  rig.harness().window().requestActivate();
  CHECK(drive_until(
      [&] { return rig.item("downloadDataButton").hasActiveFocus(); },
      patience));
  // No error: a saveTo without a proposal would post one.
  CHECK(rig.shell.state().notifications()->rowCount({}) == toasts);
  // And the proposal is gone.
  rig.saver().saveTo(rig.asked_file());
  CHECK_FALSE(rig.saver().busy());
}

// Qt's dialog, and GTK's and the desktop portal's on Linux, ask about the name
// as typed, so ExportFileDialog adds no suffix to it afterwards: "water" would
// become "water.csv", which nobody was asked about.
TEST_CASE("The file written is the one that Qt's dialog asked about",
          "[ui][export][save]") {
  SaveRig rig;
  const std::filesystem::path with_suffix = rig.dir.path() / "water.csv";
  write_file(with_suffix, "keep me");
  rig.export_csv();

  SECTION("a name without a suffix is written as typed, with no question") {
    rig.save_as(QStringLiteral("water"));
    CHECK(rig.question().isEmpty());
    REQUIRE(drive_until([&] { return not rig.saving(); }, patience));
    rig.finish();
    CHECK(file_text(with_suffix) == "keep me");
    CHECK(file_text(rig.dir.path() / "water").contains("water_level"));
  }

  SECTION("an existing name is asked about by that name") {
    rig.save_as(QStringLiteral("water.csv"));
    REQUIRE(
        drive_until([&] { return not rig.question().isEmpty(); }, patience));
    CHECK(rig.question() == QStringLiteral("water.csv already exists."));
    CHECK(file_text(with_suffix) == "keep me");
    SECTION("No keeps it") {
      rig.press("No");
      REQUIRE(drive_until([&] { return rig.question().isEmpty(); }, patience));
      CHECK(rig.saving());
      rig.press("Cancel");
      REQUIRE(drive_until([&] { return not rig.saving(); }, patience));
      CHECK_FALSE(rig.saver().busy());
      CHECK(file_text(with_suffix) == "keep me");
    }
    SECTION("Yes replaces it") {
      rig.press("Yes");
      REQUIRE(drive_until([&] { return not rig.saving(); }, patience));
      rig.finish();
      CHECK(file_text(with_suffix).contains("water_level"));
    }
  }
}

TEST_CASE("The save dialog writes the proposed file when it is accepted as is",
          "[ui][export][save]") {
  SaveRig rig;
  rig.export_csv();
  const QString proposed = rig.asked_file().toLocalFile();
  // macOS and Windows add the filter's suffix to a name typed without one.
  CHECK(rig.save_dialog().property("nameFilters").toStringList() ==
        QStringList{rig.asked_filter()});
  REQUIRE_FALSE(QFile::exists(proposed));
  rig.press("Save");
  REQUIRE(drive_until([&] { return not rig.saving(); }, patience));
  rig.finish();
  CHECK(QFile::exists(proposed));
}

// For review, not a test: run it by its tag.
TEST_CASE("The export dialog's pictures", "[.][export-screenshot]") {
  const auto save = [](QuickHarness& harness, const QString& name) {
    // The transitions' time, and the saving bar's to come into view.
    QElapsedTimer since;
    since.start();
    REQUIRE(drive_until([&] { return since.elapsed() > 900; }, patience));
    const QDir dir{QStringLiteral(MOV_SCREENSHOT_DIR)};
    REQUIRE(dir.mkpath(QStringLiteral(".")));
    const QString path = dir.filePath(name);
    REQUIRE(harness.window().grabWindow().save(path));
    WARN("Screenshot: " << path.toStdString());
  };
  for (const ShellWindow size : {ShellWindow::usual, ShellWindow::narrowest}) {
    ExportRig rig{size};
    const QString window = size == ShellWindow::usual ? QStringLiteral("1280")
                                                      : QStringLiteral("960");
    for (const bool dark : {false, true}) {
      rig.shell.state().appearance()->setTheme(
          dark ? mov::app::Appearance::Theme::Dark
               : mov::app::Appearance::Theme::Light);
      const QString theme =
          dark ? QStringLiteral("dark") : QStringLiteral("light");
      set_token_input(rig.harness(), "dark", dark);
      rig.open();
      save(rig.harness(),
           QStringLiteral("export-refused-%1-%2.png").arg(window, theme));
      {
        GlobalPool pool{1};
        pool.hold(1);
        start_export(rig, rig.dir.path() / "a.csv");
        save(rig.harness(),
             QStringLiteral("export-saving-%1-%2.png").arg(window, theme));
        rig.saver().cancel();
      }
      REQUIRE(drive_until([&] { return not rig.saver().busy(); }, patience));
      rig.harness().press_key(Qt::Key_Escape);
      REQUIRE(wait_until_closed(rig.dialog()));
      {
        GlobalPool pool{1};
        pool.hold(1);
        start_export(rig, rig.dir.path() / "b.csv");
        REQUIRE_FALSE(rig.shell.state().quitGuard()->requestQuit());
        save(rig.harness(),
             QStringLiteral("quit-%1-%2.png").arg(window, theme));
        rig.harness().press_key(Qt::Key_Escape);
        rig.saver().cancel();
      }
      REQUIRE(drive_until([&] { return not rig.saver().busy(); }, patience));
      REQUIRE(wait_until_closed(*popup_named(rig.harness(), "quitDialog")));
    }
  }
}

TEST_CASE("The export dialog names the series that the user changed",
          "[ui][export]") {
  ExportRig rig;
  auto& projects = *rig.shell.state().projectLayers();
  const mov::view::LayerId layer =
      app::add_table(projects, app::run_table(), QStringLiteral("run.nc"));
  app::shift(projects, layer, 0.12);
  rig.shell.state().selection()->select(
      mov::view::ProjectStationRef{.layer = layer, .station = 0});
  REQUIRE(
      drive_until([&rig] { return rig.series().rowCount({}) == 3; }, patience));
  rig.open();
  CHECK(QAccessible::queryAccessibleInterface(&rig.item("exportButton"))
            ->text(QAccessible::Description) ==
        QStringLiteral("1 series has your changes"));
  const std::string tree = rig.harness().accessibility_tree().toStdString();
  INFO(tree);
  CHECK(
      tree.contains("    Grouping \"In this file with your changes\"\n"
                    "      StaticText \"Water level: raised 0.12 m\"\n"));
}
