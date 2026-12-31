// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The files that are made of a layer of high-water marks: what is proposed, for
// which layer and under which name, and that what is saved is the marks.

#include <QChar>
#include <QObject>
#include <QSizeF>
#include <QString>
#include <QThreadPool>
#include <QUrl>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "hwm_fixtures.hpp"
#include "map_pointer_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/app/export.hpp"
#include "mov/app/export_source.hpp"
#include "mov/app/hwm_export.hpp"
#include "mov/app/hwm_plot_panel.hpp"
#include "mov/app/image_page.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/plot_picture.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/io/hwm_file.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/export.hpp"
#include "mov/view/layer_id.hpp"

namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using app::Export;
using mov::test::ScratchDir;
using mov::test::app::add_marks;
using mov::test::app::PointerRig;
using mov::test::app::spread_marks;
using namespace std::chrono_literals;

namespace {

/// A chart of which there is nothing.
[[nodiscard]] app::ExportSource no_chart(const app::Chart& chart) {
  return {
      .chart = chart,
      .snapshot = []() -> std::expected<view::ExportSnapshot, app::NoSnapshot> {
        return std::unexpected{app::NoSnapshot{app::NothingSelected{}}};
      },
      .words = [] { return app::PictureWords{}; },
      .on_change = [](QObject*, const std::function<void()>&) {}};
}

struct Rig : PointerRig {
  /// Saves what was proposed in `dir`, under the name proposed. The file.
  std::filesystem::path save(const QUrl& proposed, const ScratchDir& dir) {
    REQUIRE(not proposed.isEmpty());
    const std::filesystem::path file = dir / proposed.fileName().toStdString();
    exporter.saveTo(QUrl::fromLocalFile(QString::fromStdString(file.string())));
    REQUIRE(
        mov::test::drive_until([this] { return not exporter.busy(); }, 60s));
    return file;
  }

  app::Chart chart{time, time};
  app::NotificationListModel toasts{time};
  app::NetcdfQueue queue;
  QThreadPool image_pool;
  Export exporter{app::ExportServices{
      .station = no_chart(chart),
      .compare = no_chart(chart),
      .netcdf = queue,
      .image_page = [](view::ImageFormat,
                       std::size_t) { return app::ImagePage{}; },
      .image_pool = image_pool,
      .toasts = toasts,
      .clock = time,
      .timers = time}};
  app::HwmPlotPanel plot{projects, selection, hover, time};
  std::vector<view::ImageFormat> asked;
  app::HwmExport files{
      {.layers = projects, .plot = plot, .clock = time},
      [this](view::ImageFormat format) {
        asked.push_back(format);
        return app::PlotPage{
            .size = {960.0, 720.0},
            .max_height = 720.0,
            .dpi = app::logical_dpi,
            .line_widths = {},
            .text_size =
                [](const QString& text, app::PictureFont) {
                  return QSizeF{7.0 * static_cast<double>(text.size()), 14.0};
                },
            .paint = [](const app::PlotPicture& picture,
                        const core::StopToken&) -> app::ImageBytes {
              return "a plot of " + picture.title.toUtf8() + ", " +
                     picture.texts.at(1).text.toUtf8() + ", " +
                     picture.texts.at(2).text.toUtf8();
            },
            .paint_on = app::PaintThread::pool};
      },
      exporter};
};

}  // namespace

TEST_CASE("a layer's marks are saved as a file that reads back",
          "[app][hwm][export]") {
  const ScratchDir dir;
  Rig rig;
  const core::MarkUnit unit =
      GENERATE(core::MarkUnit::meter, core::MarkUnit::foot);
  const view::LayerId id =
      add_marks(rig.projects, QStringLiteral("Ivan"), spread_marks(), unit);
  const QUrl proposed = rig.files.proposeMarks(id);
  CHECK(proposed.fileName() == QStringLiteral("marks-Ivan.csv"));
  const std::string text = mov::test::read_bytes(rig.save(proposed, dir));
  // Those of the file, whatever the units shown are.
  const std::vector<core::HighWaterMark>& marks =
      rig.projects.marks(id)->data()->content.marks;
  CHECK(text == mov::io::format_hwm_csv(marks, core::length_unit(unit)));
  const auto read = mov::io::parse_hwm_csv(text, core::length_unit(unit), {});
  REQUIRE(read);
  REQUIRE(read->value.size() == marks.size());
  // Drawn in the same class each.
  CHECK(
      std::ranges::equal(read->value, marks, [](const auto& a, const auto& b) {
        return a.modeled.index() == b.modeled.index();
      }));
}

TEST_CASE("a layer's name is only a part of a file's name",
          "[app][hwm][export]") {
  Rig rig;
  const auto [name, proposed] = GENERATE(table<QString, QString>(
      {{QStringLiteral("../../etc/passwd"), {}},
       {QStringLiteral("C:\\CON"), {}},
       {QStringLiteral("a\nb:c*d?"), {}},
       {QStringLiteral("x").repeated(5000), {}},
       {QStringLiteral("ivan_marks.csv"),
        QStringLiteral("marks-ivan_marks.csv")},
       {QStringLiteral("  "), QStringLiteral("marks.csv")}}));
  INFO(name.first(std::min(name.size(), qsizetype{40})).toStdString());
  const view::LayerId id = add_marks(rig.projects, name, spread_marks());
  const QUrl file = rig.files.proposeMarks(id);
  REQUIRE(not file.isEmpty());
  const QString got = file.fileName();
  INFO(got.toStdString());
  if (not proposed.isEmpty()) {
    CHECK(got == proposed);
  }
  CHECK(got.startsWith(QStringLiteral("marks")));
  CHECK(got.endsWith(QStringLiteral(".csv")));
  CHECK(got.toUtf8().size() <= 255);
  CHECK(std::ranges::none_of(
      got, [](QChar c) { return QStringLiteral("/\\:*?\n").contains(c); }));
  // In the folder that any other export is proposed in.
  CHECK(file.adjusted(QUrl::RemoveFilename) ==
        rig.exporter
            .propose(app::TextToSave{.file_name = "x.csv",
                                     .text = [] { return std::string{}; }})
            .adjusted(QUrl::RemoveFilename));
}

TEST_CASE("the plot that is open is saved as an image", "[app][hwm][export]") {
  const ScratchDir dir;
  Rig rig;
  const view::LayerId id =
      add_marks(rig.projects, QStringLiteral("Ivan"), spread_marks());
  // Nothing is plotted.
  CHECK(rig.files.proposePlot(Export::Format::Png).isEmpty());
  rig.plot.open(id);
  CHECK(rig.files.proposePlot(Export::Format::Csv).isEmpty());
  CHECK(rig.asked.empty());
  const auto [format, name, asked] =
      GENERATE(table<Export::Format, QString, view::ImageFormat>(
          {{Export::Format::Png, QStringLiteral("scatter-Ivan.png"),
            view::ImageFormat::png},
           {Export::Format::Pdf, QStringLiteral("scatter-Ivan.pdf"),
            view::ImageFormat::pdf}}));
  const QUrl proposed = rig.files.proposePlot(format);
  CHECK(proposed.fileName() == name);
  CHECK(rig.asked == std::vector{asked});
  // What is done to it later does not reach the image.
  rig.plot.close();
  const std::string image = mov::test::read_bytes(rig.save(proposed, dir));
  CHECK(image.starts_with("a plot of Ivan, 5 marks · 1 dry, MetOceanViewer "));
}

TEST_CASE("nothing is proposed of a layer that is gone, nor while one saves",
          "[app][hwm][export]") {
  const ScratchDir dir;
  Rig rig;
  const view::LayerId id =
      add_marks(rig.projects, QStringLiteral("Ivan"), spread_marks());
  CHECK(rig.files.proposeMarks({}).isEmpty());
  rig.plot.open(id);
  const QUrl first = rig.files.proposeMarks(id);
  rig.exporter.saveTo(QUrl::fromLocalFile(
      QString::fromStdString((dir / "first.csv").string())));
  REQUIRE(rig.exporter.busy());
  CHECK(rig.files.proposeMarks(id).isEmpty());
  CHECK(rig.files.proposePlot(Export::Format::Png).isEmpty());
  REQUIRE(mov::test::drive_until([&] { return not rig.exporter.busy(); }, 60s));
  // The one that ran is not harmed by its layer's going.
  const QUrl second = rig.files.proposeMarks(id);
  rig.projects.remove(0);
  CHECK(rig.save(second, dir) == dir / "marks-Ivan.csv");
  CHECK(rig.files.proposeMarks(id).isEmpty());
  CHECK(rig.files.proposePlot(Export::Format::Png).isEmpty());
}

TEST_CASE("a plot without a wet mark is no image, but its marks are a file",
          "[app][hwm][export]") {
  Rig rig;
  const view::LayerId id =
      add_marks(rig.projects, QStringLiteral("Dry"),
                {mov::test::app::observed_mark(1.0, std::nullopt)});
  rig.plot.open(id);
  CHECK(rig.files.proposePlot(Export::Format::Png).isEmpty());
  CHECK_FALSE(rig.files.proposeMarks(id).isEmpty());
}
