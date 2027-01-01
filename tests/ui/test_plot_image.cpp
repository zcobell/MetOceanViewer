// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The scatter plot of high-water marks as a PNG and as a PDF, read back: what
// the plot in the window has, in the colors of the window or of paper. The
// layout is tests/app/test_plot_picture.cpp's. The hidden "[screenshot]" case
// writes pictures for review, in build/<preset>/tests/ui/screenshots/.

#include <QByteArray>
#include <QColor>
#include <QFile>
#include <QIODevice>
#include <QImage>
#include <QList>
#include <QLocale>
#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QProcess>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSize>
#include <QSizeF>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <QTemporaryFile>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <iterator>
#include <optional>
#include <random>
#include <ranges>
#include <utility>
#include <vector>

#include "../app/hwm_fixtures.hpp"
#include "control_checklist.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/hwm_plot_panel.hpp"
#include "mov/app/plot_picture.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/total_size.hpp"
#include "mov/test/must.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/chart/chart_image.hpp"
#include "mov/ui/chart/plot_painter.hpp"
#include "mov/view/export.hpp"
#include "mov/view/layer_id.hpp"
#include "pdf_reader.hpp"
#include "shell_rig.hpp"

using namespace mov::test;
using namespace std::chrono_literals;
using mov::app::PlotPicture;
using mov::ui::PictureTheme;
using mov::view::ImageFormat;

namespace {

const QLocale american{QLocale::English, QLocale::UnitedStates};

/// A layer whose plot is open, and its images as Export has them made.
struct PlotImageRig {
  explicit PlotImageRig(
      std::vector<mov::core::HighWaterMark> marks = app::spread_marks())
      : id{app::add_marks(*shell.state().projectLayers(),
                          QStringLiteral("Ivan"), std::move(marks))} {
    shell.state().hwmPlot()->open(id);
  }

  void set_dark(bool dark) {
    using Theme = mov::app::Appearance::Theme;
    shell.state().appearance()->setTheme(dark ? Theme::Dark : Theme::Light);
    set_token_input(shell.harness, "dark", dark);
    REQUIRE(token(shell.harness, "dark").toBool() == dark);
  }
  [[nodiscard]] mov::ui::PlotStyle style(PictureTheme theme) {
    return mov::ui::plot_style(shell.harness.engine(), theme);
  }
  [[nodiscard]] mov::app::PlotPage page(ImageFormat format) {
    return mov::ui::plot_page(shell.harness.engine(), format, american);
  }
  [[nodiscard]] mov::app::HwmPlotted plotted() {
    return must(shell.state().hwmPlot()->plotted());
  }
  [[nodiscard]] PlotPicture picture(const mov::app::PlotPage& page) {
    return must(mov::app::plot_picture({.plot = plotted(),
                                        .size = page.size,
                                        .dpi = page.dpi,
                                        .footer = QStringLiteral("made here"),
                                        .text_size = page.text_size,
                                        .most_discs = page.most_discs}));
  }
  [[nodiscard]] QByteArray file(ImageFormat format) {
    const mov::app::PlotPage its_page = page(format);
    const auto bytes = its_page.paint(picture(its_page), {});
    REQUIRE(bytes.has_value());
    return *bytes;
  }

  ScratchDir dir;
  ShellRig shell{dir.path()};
  mov::view::LayerId id;
};

[[nodiscard]] QImage decoded(const QByteArray& png) {
  QImage image;
  REQUIRE(image.loadFromData(png, "PNG"));
  return image;
}

[[nodiscard]] bool alike(const QColor& a, const QColor& b) {
  constexpr int tolerance = 12;
  return std::abs(a.red() - b.red()) <= tolerance and
         std::abs(a.green() - b.green()) <= tolerance and
         std::abs(a.blue() - b.blue()) <= tolerance;
}

/// Whether `wanted` is within `reach` pixels of `at`.
[[nodiscard]] bool shows(const QImage& image, QPointF at, const QColor& wanted,
                         int reach) {
  const auto near = std::views::iota(-reach, reach + 1);
  return std::ranges::any_of(near, [&](int dy) {
    return std::ranges::any_of(near, [&](int dx) {
      const QPoint pixel = at.toPoint() + QPoint{dx, dy};
      return image.rect().contains(pixel) and
             alike(image.pixelColor(pixel), wanted);
    });
  });
}

/// As many marks over the whole plot, so that few discs share a place.
[[nodiscard]] std::vector<mov::core::HighWaterMark> scattered(int count) {
  std::mt19937 any{1};  // NOLINT(cert-msc51-cpp): the same every time
  std::uniform_real_distribution<double> height{0.0, 5.0};
  std::vector<mov::core::HighWaterMark> marks;
  std::ranges::generate_n(std::back_inserter(marks), count, [&] {
    const double observed = height(any);
    return app::observed_mark(observed, height(any));
  });
  return marks;
}

[[nodiscard]] std::size_t discs_of(const PlotPicture& picture) {
  return mov::core::total_size(
      picture.discs | std::views::transform(&mov::app::PlotDiscs::centers));
}

}  // namespace

TEST_CASE("a PNG of the plot is the plot in the theme shown",
          "[ui][plot_image]") {
  // Errors of +1, +1 and +1.5 m, and a dry one, on axes from 0 to 5 m.
  PlotImageRig rig{{app::observed_mark(1.0, 2.0), app::observed_mark(2.0, 3.0),
                    app::observed_mark(3.0, 4.5),
                    app::observed_mark(4.0, std::nullopt)}};
  const bool dark = GENERATE(false, true);
  CAPTURE(dark);
  rig.set_dark(dark);
  const mov::app::PlotPage page = rig.page(ImageFormat::png);
  CHECK(page.paint_on == mov::app::PaintThread::pool);
  const PlotPicture picture = rig.picture(page);
  const auto bytes = page.paint(picture, {});
  REQUIRE(bytes.has_value());
  const QImage image = decoded(*bytes);
  CHECK(image.size() == QSize{1920, 1440});
  CHECK_FALSE(image.hasAlphaChannel());

  const mov::ui::PlotStyle style = rig.style(PictureTheme::shown);
  CHECK((style.picture.surface.lightness() < 40) == dark);
  CHECK(alike(image.pixelColor(0, 0), style.picture.surface));
  const auto place = [&picture](double observed, double modeled) {
    return QPointF{
        picture.plot.left() + (picture.plot.width() * observed / 5.0),
        picture.plot.bottom() - (picture.plot.height() * modeled / 5.0)};
  };
  CHECK(shows(image, place(1.0, 2.0), style.discs.fills[6], 0));
  CHECK(shows(image, place(2.0, 3.0), style.discs.fills[6], 0));
  CHECK(shows(image, place(3.0, 4.5), style.discs.fills[7], 0));
  CHECK(shows(image, place(2.0, 3.0), style.discs.edge, 14));
  CHECK(shows(image, place(4.55, 4.55), style.picture.text_secondary, 2));
  CHECK(shows(image, place(2.55, 3.92), style.accent, 2));
  // In the band, and under it.
  CHECK(shows(image, place(0.7, 1.7), style.band, 0));
  CHECK_FALSE(alike(style.band, style.picture.surface));
  CHECK(shows(image, place(4.6, 1.5), style.picture.surface, 0));
  // The bars have their classes' colors.
  REQUIRE(picture.bars.size() == 2);
  CHECK(
      shows(image, picture.bars.front().box.center(), style.discs.fills[6], 0));
}

TEST_CASE("a plot's colors are opaque, and those of the window",
          "[ui][plot_image]") {
  PlotImageRig rig;
  rig.set_dark(true);
  const mov::ui::PlotStyle shown = rig.style(PictureTheme::shown);
  const mov::ui::PlotStyle light = rig.style(PictureTheme::light);
  CHECK(shown.accent == token(rig.shell.harness, "textAccent").value<QColor>());
  CHECK(light.accent != shown.accent);
  CHECK(light.picture.surface == QColor{Qt::white});
  for (const mov::ui::PlotStyle& style : {shown, light}) {
    CHECK(style.discs.fills.size() == 8);
    CHECK(style.band.alpha() == 255);
    CHECK(style.discs.edge.alpha() == 255);
    CHECK(style.band_dashes.size() == 2);
    CHECK(style.discs.radius > style.discs.edge_width);
    CHECK(style.discs.edge_width > 0.0);
  }
  rig.set_dark(false);
  CHECK(rig.style(PictureTheme::shown).accent == light.accent);
  CHECK(rig.style(PictureTheme::shown).band == light.band);
}

TEST_CASE("a class without a color is not drawn", "[ui][plot_image]") {
  // On no line of the plot.
  PlotImageRig rig{{app::observed_mark(1.13, 2.07)}};
  const PlotPicture picture = rig.picture(rig.page(ImageFormat::png));
  mov::ui::PlotStyle style = rig.style(PictureTheme::light);
  style.discs.fills.clear();
  const auto bytes = mov::ui::paint_plot_png(picture, style, {});
  REQUIRE(bytes.has_value());
  const QImage image = decoded(*bytes);
  const auto unpainted = [&image, &style](QPointF at) {
    return alike(image.pixelColor(at.toPoint()), style.picture.surface);
  };
  const auto in_plot =
      std::ranges::find_if(picture.discs, [&](const mov::app::PlotDiscs& of) {
        return not of.centers.isEmpty() and
               picture.plot.contains(of.centers.front());
      });
  REQUIRE(in_plot != picture.discs.end());
  CHECK(unpainted(in_plot->centers.front()));
  REQUIRE(picture.bars.size() == 1);
  CHECK(unpainted(picture.bars.front().box.center()));
}

TEST_CASE("a PDF of the plot has its words as text, for paper",
          "[ui][plot_image]") {
  PlotImageRig rig;
  rig.set_dark(true);
  CHECK(rig.page(ImageFormat::pdf).paint_on == mov::app::PaintThread::gui);
  const PdfReader pdf{rig.file(ImageFormat::pdf)};
  CHECK(pdf.pages() == 1);
  CHECK(pdf.page_size() == QSizeF{792.0, 612.0});
  CHECK(pdf.title() == QStringLiteral("Ivan"));
  // Joined: a σ comes from another font, so it is a text of its own.
  const QString text = pdf.texts().join(QString{});
  INFO(text.toStdString());
  const mov::app::HwmPlotShown shown = rig.plotted().shown;
  for (const QString& wanted :
       {shown.title, shown.facts, shown.keys.regression, shown.keys.agreement,
        shown.keys.band, shown.statistics.back().label,
        shown.statistics.back().value, shown.classes.front().range,
        QStringLiteral("Observed"), QStringLiteral("Modeled"),
        QStringLiteral("Modeled − observed"), QStringLiteral("made here")}) {
    INFO(wanted.toStdString());
    CHECK(text.contains(wanted));
  }
  // Nothing transparent, and no pixels.
  static const QRegularExpression opacity{
      QStringLiteral(R"(/(?:ca|CA) (\S+))")};
  for (const auto& found : opacity.globalMatch(pdf.file())) {
    CHECK(found.captured(1).toDouble() == 1.0);
  }
  CHECK_FALSE(pdf.file().contains(QStringLiteral("/Subtype /Image")));
}

TEST_CASE("a PDF has no more discs than the window has the time for",
          "[ui][plot_image]") {
  constexpr std::size_t most = mov::ui::pdf_most_discs;
  PlotImageRig rig{scattered(2 * static_cast<int>(most))};
  CHECK(discs_of(rig.picture(rig.page(ImageFormat::pdf))) <= most);
  CHECK(discs_of(rig.picture(rig.page(ImageFormat::png))) > most);
}

TEST_CASE("qpdf finds no fault in a PDF of the plot", "[ui][plot_image]") {
  const QString qpdf = QStandardPaths::findExecutable(QStringLiteral("qpdf"));
  if (qpdf.isEmpty()) {
    SKIP("qpdf is not installed (the dev image has it)");
  }
  PlotImageRig rig;
  QTemporaryFile file;
  REQUIRE(file.open());
  const QByteArray bytes = rig.file(ImageFormat::pdf);
  REQUIRE(file.write(bytes) == bytes.size());
  file.close();
  QProcess check;
  check.setProcessChannelMode(QProcess::MergedChannels);
  check.start(qpdf, {QStringLiteral("--check"), file.fileName()});
  REQUIRE(drive_until(
      [&check] { return check.state() == QProcess::NotRunning; }, 30s));
  INFO(check.readAll().toStdString());
  CHECK(check.exitStatus() == QProcess::NormalExit);
  CHECK(check.exitCode() == 0);
}

TEST_CASE("the painting of a plot ends when it is asked to",
          "[ui][plot_image]") {
  PlotImageRig rig;
  const ImageFormat format = GENERATE(ImageFormat::png, ImageFormat::pdf);
  const mov::app::PlotPage page = rig.page(format);
  const PlotPicture picture = rig.picture(page);
  CHECK_FALSE(page.paint(picture, mov::core::StopToken{[] { return true; }}));
}

TEST_CASE("Pictures of the plot's images", "[.][screenshot][plot_image]") {
  // Enough marks to crowd.
  std::vector<mov::core::HighWaterMark> marks;
  std::ranges::transform(
      std::views::iota(0, 300), std::back_inserter(marks), [](int i) {
        const double x = 0.5 + (0.0143 * i);
        const double error = 0.9 * std::sin(i * 1.7) * std::cos(i * 0.31);
        return app::observed_mark(
            x, i % 23 == 0 ? std::nullopt
                           : std::optional{std::max(0.05, x + 0.15 + error)});
      });
  PlotImageRig rig{std::move(marks)};
  const std::filesystem::path dir{MOV_SCREENSHOT_DIR};
  std::filesystem::create_directories(dir);
  const auto write = [&dir](const char* name, const QByteArray& bytes) {
    QFile file{dir / name};
    REQUIRE(file.open(QIODevice::WriteOnly));
    REQUIRE(file.write(bytes) == bytes.size());
  };
  write("plot-image-light.png", rig.file(ImageFormat::png));
  write("plot-image.pdf", rig.file(ImageFormat::pdf));
  rig.set_dark(true);
  write("plot-image-dark.png", rig.file(ImageFormat::png));
  // The menu that asks for them.
  QQuickWindow& window = rig.shell.harness.window();
  const QQuickItem& button = *item_in(
      *item_named(rig.shell.harness, "detailsFrame"), "exportPlotButton");
  click_as_shown(rig.shell.harness, button);
  auto* const menu = button.findChild<QObject*>("hwmExportMenu");
  REQUIRE(menu != nullptr);
  REQUIRE(wait_until_opened(*menu));
  REQUIRE(window.grabWindow().save(
      QString::fromStdString((dir / "plot-export-menu.png").string())));
}

// For the bound on what a PDF may take of the GUI thread. In a release build:
//   mov_ui_tests "[benchmark][plot_image]"
TEST_CASE("Many marks as an image", "[.][benchmark][plot_image]") {
  const int count = GENERATE(10'000, 100'000, 1'000'000);
  PlotImageRig rig{scattered(count)};
  for (const ImageFormat format : {ImageFormat::png, ImageFormat::pdf}) {
    const mov::app::PlotPage page = rig.page(format);
    using Clock = std::chrono::steady_clock;
    const auto before = Clock::now();
    const PlotPicture picture = rig.picture(page);
    const auto laid_out = Clock::now();
    const QByteArray bytes = page.paint(picture, {}).value();
    const auto painted = Clock::now();
    using Milliseconds = std::chrono::duration<double, std::milli>;
    WARN(std::format(
        "{} marks as {}: {} discs, laid out in {:.0f} ms, painted in {:.0f} "
        "ms, {} KB",
        count, format == ImageFormat::png ? "PNG" : "PDF", discs_of(picture),
        Milliseconds{laid_out - before}.count(),
        Milliseconds{painted - laid_out}.count(), bytes.size() / 1000));
  }
}
