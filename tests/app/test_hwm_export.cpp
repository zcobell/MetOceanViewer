// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The files that are made of a layer of high-water marks: what is proposed, for
// which layer and under which name, and that what is saved is the marks.

#include <QChar>
#include <QSizeF>
#include <QString>
#include <QThreadPool>
#include <QUrl>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "export_test_support.hpp"
#include "hwm_fixtures.hpp"
#include "map_pointer_rig.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/app/file_saver.hpp"
#include "mov/app/hwm_export.hpp"
#include "mov/app/hwm_plot_panel.hpp"
#include "mov/app/image_job.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/plot_picture.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/to_list.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/io/hwm_file.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/view/export.hpp"
#include "mov/view/layer_id.hpp"

namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using app::FileSaver;
using PlotFormat = app::HwmExport::PlotFormat;
using mov::test::ScratchDir;
using mov::test::app::add_marks;
using mov::test::app::hwm_layer;
using mov::test::app::Meeting;
using mov::test::app::PointerRig;
using mov::test::app::spread_marks;
using mov::test::app::url_of;
using namespace std::chrono_literals;

namespace {

struct Rig : PointerRig {
  /// Saves what was proposed in `dir`, under the name proposed. The file.
  std::filesystem::path save(const QUrl& proposed, const ScratchDir& dir) {
    REQUIRE(not proposed.isEmpty());
    const std::filesystem::path file = dir / proposed.fileName().toStdString();
    saver.saveTo(url_of(file));
    REQUIRE(mov::test::drive_until([this] { return not saver.busy(); }, 60s));
    return file;
  }

  app::NotificationListModel toasts{time};
  app::NetcdfQueue queue;
  QThreadPool image_pool;
  Meeting meeting{std::nullopt};
  FileSaver saver{app::FileSaverServices{.netcdf = queue,
                                         .image_pool = image_pool,
                                         .toasts = toasts,
                                         .clock = time,
                                         .timers = time,
                                         .watch_stop = meeting.watch()}};
  app::HwmPlotPanel plot{projects, selection, hover, time};
  std::vector<view::ImageFormat> asked;
  app::HwmExport files{
      {.layers = projects, .plot = plot, .clock = time, .saver = saver},
      [this](view::ImageFormat format) {
        asked.push_back(format);
        return app::PlotPage{
            {.size = {960.0, 720.0},
             .dpi = app::logical_dpi,
             .text_size =
                 [](const QString& text, app::PictureFont) {
                   return QSizeF{7.0 * static_cast<double>(text.size()), 14.0};
                 },
             // All its texts, a line each.
             .paint = [](const app::PlotPicture& picture,
                         const core::StopToken&) -> app::ImageBytes {
               return app::to_list(picture.texts | std::views::transform(
                                                       &app::PictureText::text))
                   .join(u'\n')
                   .toUtf8();
             },
             .paint_on = app::PaintThread::pool},
            1000};
      }};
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
  // Opened again, each is drawn in its class.
  auto read = mov::io::parse_hwm_csv(text, core::length_unit(unit), {});
  REQUIRE(read);
  const app::HwmLayer again =
      hwm_layer(rig.projects.reserve_id(), std::move(read->value), unit);
  CHECK(std::ranges::equal(again.payload().categories(),
                           rig.projects.marks(id)->payload().categories()));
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
  // In the folder that any other file is proposed in.
  rig.saver.dropProposal();
  CHECK(file.adjusted(QUrl::RemoveFilename) ==
        rig.saver.propose({.file_name = "x.csv", .content = app::TextWriter{}})
            .adjusted(QUrl::RemoveFilename));
}

TEST_CASE("the plot that is open is saved as an image", "[app][hwm][export]") {
  const ScratchDir dir;
  Rig rig;
  const view::LayerId id =
      add_marks(rig.projects, QStringLiteral("Ivan"), spread_marks());
  // Nothing is plotted.
  CHECK(rig.files.proposePlot(PlotFormat::Png).isEmpty());
  rig.plot.open(id);
  CHECK(rig.asked.empty());
  const auto [format, name, asked] =
      GENERATE(table<PlotFormat, QString, view::ImageFormat>(
          {{PlotFormat::Png, QStringLiteral("scatter-Ivan.png"),
            view::ImageFormat::png},
           {PlotFormat::Pdf, QStringLiteral("scatter-Ivan.pdf"),
            view::ImageFormat::pdf}}));
  const QUrl proposed = rig.files.proposePlot(format);
  CHECK(proposed.fileName() == name);
  CHECK(rig.asked == std::vector{asked});
  // What is done to it later does not reach the image.
  rig.plot.close();
  const std::string image = mov::test::read_bytes(rig.save(proposed, dir));
  CHECK(image.contains("Ivan\n"));
  CHECK(image.contains("5 marks · 1 dry\n"));
  CHECK(image.contains("MetOceanViewer "));
}

TEST_CASE("nothing is proposed of a layer that is gone, nor while one saves",
          "[app][hwm][export]") {
  const ScratchDir dir;
  mov::test::GlobalPool pool{1};
  Rig rig;
  const view::LayerId id =
      add_marks(rig.projects, QStringLiteral("Ivan"), spread_marks());
  CHECK(rig.files.proposeMarks({}).isEmpty());
  rig.plot.open(id);
  const QUrl first = rig.files.proposeMarks(id);
  REQUIRE_FALSE(first.isEmpty());
  // Its save dialog is open.
  CHECK(rig.files.proposeMarks(id).isEmpty());
  CHECK(rig.files.proposePlot(PlotFormat::Png).isEmpty());
  pool.hold(1);
  rig.saver.saveTo(url_of(dir / "first.csv"));
  REQUIRE(rig.saver.busy());
  CHECK(rig.files.proposeMarks(id).isEmpty());
  CHECK(rig.files.proposePlot(PlotFormat::Png).isEmpty());
  // Not even its page was made.
  CHECK(rig.asked.empty());
  pool.release();
  REQUIRE(mov::test::drive_until([&] { return not rig.saver.busy(); }, 60s));
  // The one that ran is not harmed by its layer's going.
  const QUrl second = rig.files.proposeMarks(id);
  rig.projects.remove(0);
  CHECK(rig.save(second, dir) == dir / "marks-Ivan.csv");
  CHECK(rig.files.proposeMarks(id).isEmpty());
  CHECK(rig.files.proposePlot(PlotFormat::Png).isEmpty());
}

TEST_CASE("many marks are written in pieces, which a stop can end",
          "[app][hwm][export]") {
  const ScratchDir dir;
  Rig rig;
  const auto polls_of = [&rig, &dir](std::size_t count) {
    const view::LayerId id =
        add_marks(rig.projects, QStringLiteral("Ivan"),
                  std::vector(count, mov::test::app::observed_mark(1.0, 1.5)));
    const int before = rig.meeting.polls();
    rig.save(rig.files.proposeMarks(id), dir);
    return rig.meeting.polls() - before;
  };
  CHECK(polls_of(20'000) >= polls_of(1) + 10);
}

TEST_CASE("a plot without a wet mark is no image, but its marks are a file",
          "[app][hwm][export]") {
  Rig rig;
  const view::LayerId id =
      add_marks(rig.projects, QStringLiteral("Dry"),
                {mov::test::app::observed_mark(1.0, std::nullopt)});
  rig.plot.open(id);
  CHECK(rig.files.proposePlot(PlotFormat::Png).isEmpty());
  CHECK_FALSE(rig.files.proposeMarks(id).isEmpty());
}
