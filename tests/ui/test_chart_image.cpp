// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The chart as a PNG and as a PDF (mov/ui/chart/chart_image.hpp,
// chart_painter.hpp; docs/chart-design.md §6.4), read back: the PNG decoded,
// the PDF's page, title, texts, fonts and paths (pdf_reader.hpp). And the
// pictures for review, in build/<preset>/tests/ui/screenshots/chart-image-*.
// The hidden benchmark "[chart_image]" times six series over a year.

#include <QByteArray>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QFuture>
#include <QIODevice>
#include <QImage>
#include <QList>
#include <QLocale>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QProcess>
#include <QQmlEngine>
#include <QRect>
#include <QRectF>
#include <QRegularExpression>
#include <QSize>
#include <QSizeF>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <QTemporaryFile>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <numbers>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "../app/chart_test_support.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_page.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/part.hpp"
#include "mov/io/read.hpp"
#include "mov/io/wire/coops.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/test/design.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/ui/chart/chart_image.hpp"
#include "mov/ui/chart/chart_painter.hpp"
#include "mov/ui/chart/picture_file.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/export.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/series_display.hpp"
#include "pdf_reader.hpp"
#include "recorded_answers.hpp"

namespace app = mov::app;
namespace chart = mov::test::chart;
namespace core = mov::core;
namespace view = mov::view;
using Catch::Approx;
using mov::test::must;
using mov::test::PdfReader;
using mov::ui::PictureTheme;
using view::ImageFormat;
using namespace std::chrono_literals;

namespace {

const QLocale american{QLocale::English, QLocale::UnitedStates};
const QLocale german{QLocale::German, QLocale::Germany};

[[nodiscard]] app::StationFacts facts(const QString& name) {
  return {.name = name,
          .id = QStringLiteral("8729840"),
          .source = app::CatalogSource{core::DataSource::noaa_coops},
          .token = QStringLiteral("noaa_coops"),
          .label = QStringLiteral("NOAA CO-OPS"),
          .type = QStringLiteral("Water level"),
          .at = std::nullopt};
}

/// A made tide of `days`, every six minutes: observed with a surge and some
/// noise, and predicted.
[[nodiscard]] app::ChartContent made_tide(std::size_t days) {
  const auto level = [](double surge) {
    return [surge](std::size_t i) {
      constexpr double turn = 2.0 * std::numbers::pi;
      const double hours = static_cast<double>(i) / 10.0;
      return core::finite_or_missing(
          0.3 + (0.5 * std::sin(hours * turn / 12.42)) +
          (0.2 * std::sin(hours * turn / 25.82)) +
          (surge * (0.08 + (0.15 * std::sin(hours / 90.0)) +
                    (0.02 * std::sin(hours * 9.0)))));
    };
  };
  std::vector<chart::SeriesSpec> specs = chart::gauge_specs();
  specs.resize(2);
  specs[chart::gauge::observed].sample = level(1.0);
  specs[chart::gauge::predicted].sample = level(0.0);
  for (chart::SeriesSpec& spec : specs) {
    spec.count = days * 240;
  }
  return chart::content_from(
      specs, chart::range(chart::t0,
                          chart::t0 + (24h * static_cast<std::int64_t>(days))));
}

/// Pensacola as recorded, 19 to 29 December 2026: observed until the 23rd,
/// predicted to the end, and the residual.
[[nodiscard]] app::ChartContent recorded_gauge() {
  namespace coops = mov::io::wire::coops;
  const auto read = [](const std::string& name, const coops::Series& series) {
    auto reply =
        coops::read_data(mov::test::ui::recorded("chart/" + name).toStdString(),
                         "application/json", series, {});
    REQUIRE(reply.has_value());
    auto* const part = std::get_if<mov::io::Read<mov::io::Part>>(&*reply);
    REQUIRE(part != nullptr);
    return part->value.columns().begin()->second;
  };
  const auto datum = core::coops::Datum::mllw;
  view::DisplayedSeries shown = view::display_series(
      {{.series =
            read("coops_8729840_observed.json.gz",
                 coops::Observation{.series = core::coops::Observed::six_minute,
                                    .datum = datum}),
        .role = view::InputRole::observed,
        .surface = std::nullopt},
       {.series = read(
            "coops_8729840_predicted.json.gz",
            coops::Prediction{.interval = core::coops::PredictionInterval::six,
                              .datum = datum}),
        .role = view::InputRole::predicted,
        .surface = std::nullopt}},
      core::UnitSystem::metric);
  std::vector<app::ChartSeries> series;
  for (view::ShownSeries& s : shown.series) {
    auto label = QString::fromStdString(view::series_label(s));
    const view::SeriesColor color = s.color();
    series.push_back(
        {.series = std::make_shared<const view::ShownSeries>(std::move(s)),
         .owner = chart::station("8729840"),
         .color = color,
         .label = std::move(label),
         .starts_visible = true});
  }
  return chart::content_of(std::move(series));
}

/// The points of the first curve in a PDF's `content`, whose strokes begin in
/// `color` once the pane clips. Each stroke after the first must begin with the
/// two points its predecessor ends in; they come once.
[[nodiscard]] QList<QPointF> first_curve(const QString& content,
                                         const QRegularExpression& color) {
  const auto start =
      color.match(content, content.indexOf(QStringLiteral("W* n\n")));
  REQUIRE(start.hasMatch());
  const qsizetype begin = start.capturedEnd();
  const QString paths = content.sliced(
      begin, content.indexOf(QStringLiteral(" SCN\n"), begin) - begin);
  static const QRegularExpression step{
      QStringLiteral(R"(([\d.]+) ([\d.]+) ([ml])\n)")};
  QList<QPointF> out;
  qsizetype repeated = 0;
  for (const auto& found : step.globalMatch(paths)) {
    const QPointF point{found.captured(1).toDouble(),
                        found.captured(2).toDouble()};
    if (found.captured(3) == u'm') {
      repeated = out.isEmpty() ? 0 : 2;
    }
    if (repeated > 0) {
      CHECK(point == out[out.size() - repeated]);
      --repeated;
    } else {
      out.push_back(point);
    }
  }
  return out;
}

/// So many series of quantities that share no axis.
[[nodiscard]] app::ChartContent panes_of_their_own(std::size_t count) {
  std::vector<app::ChartSeries> series;
  for (std::size_t i = 0; i < count; ++i) {
    const std::string token = "quantity_" + std::to_string(i);
    series.push_back(
        chart::chart_series({.role = view::SeriesRole::other,
                             .quantity = must(core::GenericQuantity::parse(
                                 {.token = token, .standard_name = {}})),
                             .other_index = i},
                            chart::station("8729840")));
  }
  return chart::content_of(std::move(series));
}

/// A level by slot and hour.
using Level = std::function<double(std::size_t slot, double hours)>;

/// Tides of about 1.4 m, each slot's a meter above the one before.
[[nodiscard]] double tides_apart(std::size_t slot, double hours) {
  return static_cast<double>(slot) + (0.7 * std::sin(hours / 1.977)) +
         (0.05 * std::sin(hours * 7.0));
}

/// `count` compared stations with a series of `role` each, every six minutes.
[[nodiscard]] app::ChartContent compared(std::size_t count, std::size_t days,
                                         view::SeriesRole role,
                                         const Level& level) {
  const std::vector<chart::SeriesSpec> specs = chart::gauge_specs();
  std::vector<app::ChartSeries> members;
  for (std::size_t slot = 0; slot < count; ++slot) {
    chart::SeriesSpec spec =
        *std::ranges::find(specs, role, &chart::SeriesSpec::role);
    spec.count = days * 240;
    spec.sample = [slot, level](std::size_t i) {
      return core::finite_or_missing(
          level(slot, static_cast<double>(i) / 10.0));
    };
    auto member = chart::chart_series(
        spec, chart::station("872984" + std::to_string(slot)));
    member.color = must(view::CompareSlot::make(slot));
    member.label = QStringLiteral("Station %1").arg(slot);
    member.starts_visible = true;
    members.push_back(std::move(member));
  }
  return chart::content_of(std::move(members));
}

/// A chart and an engine with the design's Tokens, and the images of both.
class ImageRig {
 public:
  explicit ImageRig(app::ChartContent content,
                    const QString& name = QStringLiteral("Pensacola"),
                    core::Time now = chart::t0 + 200h)
      : time_{now}, facts_{facts(name)} {
    mov::test::load_design_module(harness_);
    chart_.set_content(std::move(content), app::Reset{});
  }

  [[nodiscard]] app::Chart& chart() { return chart_; }
  [[nodiscard]] QQmlEngine& engine() { return harness_.engine(); }
  void set_token(const char* name, bool value) {
    REQUIRE(mov::test::design_tokens(harness_).setProperty(name, value));
  }
  [[nodiscard]] mov::ui::PictureStyle style(PictureTheme theme) {
    return mov::ui::picture_style(engine(), theme);
  }
  [[nodiscard]] app::ChartPage page(ImageFormat format,
                                    const QLocale& locale = american) {
    return mov::ui::chart_page(engine(), format, app::picture_panes(chart_),
                               locale);
  }
  [[nodiscard]] app::ChartPicture picture(const app::ChartPage& page) {
    return app::chart_picture(
        app::picture_inputs(chart_, must(chart_.viewport()),
                            app::station_words(facts_), page, time_.now()));
  }
  /// The file, as Export has it made.
  [[nodiscard]] QByteArray file(ImageFormat format,
                                const QLocale& locale = american) {
    const app::ChartPage its_page = page(format, locale);
    const auto bytes = its_page.paint(picture(its_page), {});
    REQUIRE(bytes.has_value());
    return *bytes;
  }

 private:
  mov::test::QuickHarness harness_;
  mov::test::ManualTime time_;
  app::StationFacts facts_;
  app::Chart chart_{time_, time_};
};

[[nodiscard]] QByteArray made(
    const std::expected<QByteArray, app::ExportError>& bytes) {
  REQUIRE(bytes.has_value());
  return *bytes;
}

[[nodiscard]] QImage decoded(const QByteArray& png) {
  QImage image;
  REQUIRE(image.loadFromData(png, "PNG"));
  return image;
}

/// How far `a` is from `b`, in its farthest channel.
[[nodiscard]] int distance(const QColor& a, const QColor& b) {
  return std::max({std::abs(a.red() - b.red()), std::abs(a.green() - b.green()),
                   std::abs(a.blue() - b.blue())});
}

/// "0.050980392 0.427450984 0.811764717 SCN": the color as QPdfWriter strokes
/// with it, to three digits.
[[nodiscard]] QRegularExpression stroked_with(const QColor& color) {
  const auto part = [](double value) {
    return QString::number(std::floor(value * 1000.0) / 1000.0, 'f', 3)
               .replace(u'.', QStringLiteral("\\.")) +
           QStringLiteral("\\d*");
  };
  return QRegularExpression{QStringLiteral("(^|\\n)%1 %2 %3 SCN\\n")
                                .arg(part(static_cast<double>(color.redF())),
                                     part(static_cast<double>(color.greenF())),
                                     part(static_cast<double>(color.blueF())))};
}

}  // namespace

// ---- The style --------------------------------------------------------------

TEST_CASE("a picture is painted in the design's colors and sizes",
          "[ui][chart_image]") {
  ImageRig rig{made_tide(1)};
  const auto surface = [&rig](PictureTheme theme) {
    return rig.style(theme).surface;
  };
  CHECK(surface(PictureTheme::shown) == QColor{Qt::white});
  rig.set_token("dark", true);
  CHECK(surface(PictureTheme::shown).lightness() < 40);
  CHECK(surface(PictureTheme::light) == QColor{Qt::white});

  const auto check_whole = [](const mov::ui::PictureStyle& style) {
    std::vector<QColor> colors{style.surface, style.text_primary,
                               style.text_secondary, style.grid, style.axis};
    colors.insert(colors.end(), style.series_colors.begin(),
                  style.series_colors.end());
    colors.insert(colors.end(), style.compare_slots.begin(),
                  style.compare_slots.end());
    CHECK(style.series_colors.size() == 7);
    CHECK(std::cmp_equal(style.compare_slots.size(), view::CompareSlot::count));
    CHECK(std::ranges::all_of(colors, [](const QColor& color) {
      return color.isValid() and color.alpha() == 255;
    }));
    for (const double size :
         {style.line_widths.observed, style.line_widths.other, style.point_size,
          style.rule_width, style.now_width,
          static_cast<double>(style.faces.title_px),
          static_cast<double>(style.faces.label_px)}) {
      CHECK(size > 0.0);
    }
    CHECK(style.faces.family == QStringLiteral("Inter"));
    return style.line_widths.observed;
  };
  const double usual = check_whole(rig.style(PictureTheme::shown));
  // On paper too the lines are the window's.
  rig.set_token("highContrast", true);
  CHECK(check_whole(rig.style(PictureTheme::shown)) > usual);
  CHECK(check_whole(rig.style(PictureTheme::light)) > usual);
}

// ---- PNG --------------------------------------------------------------------

TEST_CASE("a PNG is the chart in the theme shown", "[ui][chart_image]") {
  ImageRig rig{made_tide(1)};
  for (const bool dark : {false, true}) {
    CAPTURE(dark);
    rig.set_token("dark", dark);
    const app::ChartPage page = rig.page(ImageFormat::png);
    const app::ChartPicture picture = rig.picture(page);
    const auto bytes = page.paint(picture, {});
    REQUIRE(bytes.has_value());
    const QImage image = decoded(*bytes);
    // Two pixels to a logical one, and it says so.
    CHECK(image.size() == QSize{1920, 1080});
    CHECK(image.dotsPerMeterX() == Approx(192.0 / 0.0254).margin(1.0));
    CHECK_FALSE(image.hasAlphaChannel());

    const mov::ui::PictureStyle style = rig.style(PictureTheme::shown);
    CHECK(image.pixelColor(0, 0) == style.surface);
    REQUIRE(picture.panes.size() == 1);
    // The observed line is its color at each of its points; the predicted one
    // in its dashes only.
    const auto on_line = [&](const app::PictureCurves& curves,
                             const QColor& color) {
      const QList<QPointF>& line = curves.lines.front();
      const auto hits = std::ranges::count_if(line, [&](QPointF at) {
        return image.rect().contains(at.toPoint()) and
               distance(image.pixelColor(at.toPoint()), color) < 12;
      });
      return static_cast<double>(hits) / static_cast<double>(line.size());
    };
    const auto& series = picture.panes.front().series;
    REQUIRE(series.size() == 2);
    CHECK(series[0].pattern == view::LinePattern::solid);
    CHECK(on_line(series[0], style.series_colors[0]) > 0.9);
    CHECK(series[1].pattern == view::LinePattern::short_dashes);
    const double dashes = on_line(series[1], style.series_colors[1]);
    CHECK(dashes > 0.35);
    CHECK(dashes < 0.8);
  }
}

TEST_CASE("an image has the compared stations' letters at their lines' ends",
          "[ui][chart_image]") {
  ImageRig rig{compared(3, 2, view::SeriesRole::observed, tides_apart)};
  for (const bool dark : {false, true}) {
    CAPTURE(dark);
    rig.set_token("dark", dark);
    const app::ChartPage page = rig.page(ImageFormat::png);
    const app::ChartPicture picture = rig.picture(page);
    REQUIRE(picture.letters.size() == 3);
    const QImage image = decoded(made(page.paint(picture, {})));
    const mov::ui::PictureStyle style = rig.style(PictureTheme::shown);
    for (std::size_t i = 0; i < 3; ++i) {
      const app::PictureLetter& l = picture.letters[i];
      const QColor slot = style.compare_slots[static_cast<qsizetype>(i)];
      // The disc in the slot's color, left and right of its letter.
      for (const double side : {-6.0, 6.0}) {
        const QPointF at = l.center + QPointF{side * picture.scale, 0.0};
        CHECK(distance(image.pixelColor(at.toPoint()), slot) < 12);
      }
      // The letter on it, in its own color.
      int inked = 0;
      const int reach = static_cast<int>(5.0 * picture.scale);
      for (int dy = -reach; dy <= reach; ++dy) {
        for (int dx = -reach; dx <= reach; ++dx) {
          const QColor seen =
              image.pixelColor(l.center.toPoint() + QPoint{dx, dy});
          inked += distance(seen, style.letter) < 12 ? 1 : 0;
        }
      }
      CHECK(inked > 20);
    }
  }
  // Text in a PDF, so that it can be found.
  const PdfReader pdf{rig.file(ImageFormat::pdf)};
  for (const char* const letter : {"A", "B", "C"}) {
    CHECK(pdf.texts().contains(QString::fromLatin1(letter)));
  }
}

TEST_CASE("a PNG has room for every pane", "[ui][chart_image]") {
  ImageRig rig{made_tide(1)};
  int before = 0;
  for (const std::size_t panes :
       {std::size_t{1}, std::size_t{3}, std::size_t{12}}) {
    rig.chart().set_content(panes_of_their_own(panes), app::Reset{});
    CAPTURE(panes);
    CHECK(app::picture_panes(rig.chart()) == panes);
    const app::ChartPage page = rig.page(ImageFormat::png);
    const app::ChartPicture picture = rig.picture(page);
    REQUIRE(picture.panes.size() == panes);
    CHECK(picture.panes.back().plot.height() > 100.0 * picture.scale / 2.0);
    const QImage image = decoded(made(page.paint(picture, {})));
    CHECK(image.height() > before);
    before = image.height();
  }
}

TEST_CASE("a value absurdly far outside the window does not fill the pane",
          "[ui][chart_image]") {
  // Hourly for a day, the 5th hour's sample just outside the window.
  const double far = GENERATE(1e155, 1e300, -1e300);
  CAPTURE(far);
  std::vector<chart::SeriesSpec> specs = chart::gauge_specs();
  specs.resize(1);
  specs.front().step = 1h;
  specs.front().count = 25;
  specs.front().sample = [far](std::size_t i) {
    return core::finite_or_missing(i == 5 ? far : static_cast<double>(i));
  };
  ImageRig rig{chart::content_from(specs)};
  rig.chart().zoomAt(0.5, 0.5);
  const app::ChartPage page = rig.page(ImageFormat::png);
  const app::ChartPicture picture = rig.picture(page);
  const QRect pane = picture.panes.front().plot.toRect();
  const QImage image = decoded(made(page.paint(picture, {})));
  const QColor color = rig.style(PictureTheme::shown).series_colors[0];
  int inked = 0;
  for (int y = pane.top(); y <= pane.bottom(); ++y) {
    for (int x = pane.left(); x <= pane.right(); ++x) {
      inked += distance(image.pixelColor(x, y), color) < 12 ? 1 : 0;
    }
  }
  CHECK(inked > pane.width());
  CHECK(inked < pane.width() * pane.height() / 20);
}

TEST_CASE("a line stroked in pieces is one line", "[ui][chart_image]") {
  // Bends at every point, over several pieces: gentle ones, which are joined,
  // ones so sharp that the segments are drawn singly, and both in turn.
  struct Case {
    std::string name;
    std::vector<double> steps;
    view::LinePattern pattern = view::LinePattern::solid;
  };
  const Case c = GENERATE(
      Case{.name = "gentle", .steps = {40.5}},
      Case{.name = "steep", .steps = {2.5}},
      Case{.name = "in turn", .steps = {2.5, 2.5, 2.5, 40.5, 9.5, 2.5, 40.5}},
      // One stroke: its dashes run on over the bends.
      Case{.name = "dashed",
           .steps = {40.5},
           .pattern = view::LinePattern::short_dashes},
      Case{.name = "long dashes",
           .steps = {40.5},
           .pattern = view::LinePattern::long_dashes},
      Case{.name = "dotted",
           .steps = {40.5},
           .pattern = view::LinePattern::dotted});
  CAPTURE(c.name);
  app::ChartPicture picture{.title = {},
                            .size = {4200.0, 200.0},
                            .scale = 2.0,
                            .rules = {},
                            .panes = {},
                            .letters = {},
                            .legend = {},
                            .texts = {}};
  QList<QPointF> line;
  double x = 10.5;
  for (std::size_t i = 0; i < 100; ++i) {
    line.push_back({x, i % 2 == 0 ? 60.3 : 120.6});
    x += c.steps[i % c.steps.size()];
  }
  // Straight on for a while, bend by bend.
  for (int i = 0; i < 6; ++i) {
    x += 1.0;
    line.push_back({x, 60.3 + (13.7 * i)});
  }
  picture.panes.push_back({.plot = QRectF{QPointF{}, picture.size},
                           .series = {{.color = view::SeriesColor{0},
                                       .observed = true,
                                       .pattern = c.pattern,
                                       .lines = {line},
                                       .markers = {}}}});
  ImageRig rig{made_tide(1)};
  const mov::ui::PictureStyle style = rig.style(PictureTheme::shown);
  const QImage pieces = decoded(made(mov::ui::paint_png(picture, style, {})));

  QImage whole{pieces.size(), QImage::Format_RGB32};
  whole.fill(style.surface);
  QPainter painter{&whole};
  painter.setRenderHint(QPainter::Antialiasing);
  QPen pen{style.series_colors[0], 2.0 * style.line_widths.observed,
           Qt::SolidLine, Qt::FlatCap, Qt::BevelJoin};
  const auto dash = view::dash_of(c.pattern);
  if (dash) {
    pen.setDashPattern({dash->dash, dash->gap});
  }
  painter.setPen(pen);
  painter.drawPolyline(line.constData(), static_cast<int>(line.size()));
  painter.end();

  int stroked = 0;
  int most = 0;
  for (int y = 0; y < whole.height(); ++y) {
    for (int column = 0; column < whole.width(); ++column) {
      const QColor wanted = whole.pixelColor(column, y);
      const QColor got = pieces.pixelColor(column, y);
      stroked += wanted == style.surface ? 0 : 1;
      most = std::max(most, distance(got, wanted));
    }
  }
  CHECK(stroked > 5000);
  // Where two strokes meet, their smoothed edges are blended one after the
  // other, and a single one is half a pixel longer. A gap or a missing join
  // would be most of the color's 242.
  CHECK(most <= (dash ? 0 : 128));
}

TEST_CASE("a paint told to stop makes no file", "[ui][chart_image]") {
  ImageRig rig{made_tide(365)};
  for (const ImageFormat format : {ImageFormat::png, ImageFormat::pdf}) {
    const app::ChartPage page = rig.page(format);
    const app::ChartPicture picture = rig.picture(page);
    int polls = 0;
    REQUIRE(page.paint(picture, core::StopToken{[&polls] {
                         ++polls;
                         return false;
                       }})
                .has_value());
    // A PNG's within a curve too: a year of tides is hundreds of strokes.
    REQUIRE(polls >= (format == ImageFormat::png ? 100 : 1));
    for (const int at : {0, polls / 2, polls - 1}) {
      CAPTURE(polls, at);
      int asked = 0;
      const auto stopped = page.paint(
          picture, core::StopToken{[&asked, at] { return asked++ == at; }});
      CHECK(asked == at + 1);
      CHECK((stopped == std::unexpected{app::export_cancelled()}));
    }
  }
}

TEST_CASE("a picture is laid out and painted the same on the pool",
          "[ui][chart_image]") {
  ImageRig rig{made_tide(3)};
  const app::ChartPage page = rig.page(ImageFormat::png);
  const app::PictureInputs inputs = app::picture_inputs(
      rig.chart(), must(rig.chart().viewport()),
      app::station_words(facts(QStringLiteral("Pensacola"))), page, chart::t0);
  const auto paint_it = [inputs, paint = page.paint] {
    return paint(app::chart_picture(inputs), {});
  };
  QFuture<std::expected<QByteArray, app::ExportError>> pooled =
      QtConcurrent::run(paint_it);
  REQUIRE(mov::test::drive_until([&] { return pooled.isFinished(); }, 30s));
  CHECK(made(mov::providers::take_finished(pooled)) == made(paint_it()));
}

// ---- PDF --------------------------------------------------------------------

TEST_CASE("a PDF is one landscape page that says what it is",
          "[ui][chart_image]") {
  ImageRig rig{made_tide(1)};
  const PdfReader pdf{rig.file(ImageFormat::pdf)};
  CHECK(pdf.pages() == 1);
  CHECK(pdf.page_size() == QSizeF{792.0, 612.0});
  CHECK(pdf.title() == QStringLiteral("Pensacola"));
  CHECK(pdf.creator().startsWith(QStringLiteral("MetOceanViewer")));

  const QStringList texts = pdf.texts();
  INFO(texts.join(u'\n').toStdString());
  for (const QString& wanted :
       {QStringLiteral("Pensacola"), QStringLiteral("NOAA CO-OPS · 8729840"),
        QStringLiteral("Dec 19, 2026, 00:00 CST to Dec 20, 2026, 00:00 CST"),
        QStringLiteral("Observed"), QStringLiteral("Predicted"),
        QStringLiteral("Water level (m above MLLW)"), QStringLiteral("CST"),
        QStringLiteral("-0.4"), QStringLiteral("06:00")}) {
    INFO(wanted.toStdString());
    CHECK(texts.contains(wanted));
  }
  CHECK(texts.back().startsWith(QStringLiteral("MetOceanViewer ")));
  CHECK(texts.back().endsWith(QStringLiteral("made Dec 27, 2026, 14:00 UTC")));

  // The chart's own margin and the page's are half an inch.
  const app::ChartPage page = rig.page(ImageFormat::pdf);
  const app::ChartPicture picture = rig.picture(page);
  double left = page.size.width();
  for (const app::PictureText& text : picture.texts) {
    if (text.align == app::PictureText::Align::left) {
      left = std::min(left, text.at.x());
    }
  }
  CHECK((left / page.dpi) +
            mov::ui::pdf_page(american).margins(QPageLayout::Inch).left() ==
        Approx(0.5).margin(0.005));
}

TEST_CASE("a PDF's page is the one its readers print on", "[ui][chart_image]") {
  const auto page = [](const char* locale) {
    return mov::ui::pdf_page(QLocale{QString::fromLatin1(locale)});
  };
  for (const char* const locale :
       {"en_US", "es_PR", "en_CA", "fr_CA", "es_MX", "en_PH"}) {
    INFO(locale);
    CHECK(page(locale).pageSize().id() == QPageSize::Letter);
  }
  for (const char* const locale : {"en_GB", "de_DE", "es_AR", "ja_JP", "C"}) {
    INFO(locale);
    CHECK(page(locale).pageSize().id() == QPageSize::A4);
  }
  CHECK(page("en_GB").orientation() == QPageLayout::Landscape);
  ImageRig rig{made_tide(1)};
  const PdfReader a4{rig.file(ImageFormat::pdf, german)};
  CHECK(a4.page_size() == QSizeF{842.0, 595.0});
}

TEST_CASE("qpdf finds no fault in a PDF", "[ui][chart_image]") {
  const QString qpdf = QStandardPaths::findExecutable(QStringLiteral("qpdf"));
  if (qpdf.isEmpty()) {
    SKIP("qpdf is not installed (the dev image has it)");
  }
  ImageRig rig{made_tide(3)};
  QTemporaryFile file;
  REQUIRE(file.open());
  const QByteArray bytes = rig.file(ImageFormat::pdf);
  REQUIRE(file.write(bytes) == bytes.size());
  file.close();
  QProcess check;
  check.setProcessChannelMode(QProcess::MergedChannels);
  check.start(qpdf, {QStringLiteral("--check"), file.fileName()});
  REQUIRE(mov::test::drive_until(
      [&check] { return check.state() == QProcess::NotRunning; }, 30s));
  INFO(check.readAll().toStdString());
  CHECK(check.exitStatus() == QProcess::NormalExit);
  CHECK(check.exitCode() == 0);
}

TEST_CASE("a PDF carries its fonts, and nothing transparent",
          "[ui][chart_image]") {
  ImageRig rig{made_tide(1)};
  const PdfReader pdf{rig.file(ImageFormat::pdf)};
  REQUIRE(pdf.fonts().size() == 2);  // regular and semibold
  for (const PdfReader::Font& font : pdf.fonts()) {
    INFO(font.name.toStdString());
    CHECK(font.name.startsWith(QStringLiteral("Inter")));
    CHECK(font.embedded);
  }
  static const QRegularExpression opacity{
      QStringLiteral(R"(/(?:ca|CA) (\S+))")};
  int states = 0;
  for (const auto& found : opacity.globalMatch(pdf.file())) {
    CHECK(found.captured(1).toDouble() == 1.0);
    ++states;
  }
  CHECK(states > 0);
  static const QRegularExpression mask{QStringLiteral("/SMask (\\S\\w*)")};
  for (const auto& found : mask.globalMatch(pdf.file())) {
    CHECK(found.captured(1) == QStringLiteral("/None"));
  }
  // Nor pixels.
  CHECK_FALSE(pdf.file().contains(QStringLiteral("/Subtype /Image")));
}

TEST_CASE("a PDF's lines are paths, in light colors", "[ui][chart_image]") {
  ImageRig rig{made_tide(1)};
  rig.set_token("dark", true);
  const app::ChartPage page = rig.page(ImageFormat::pdf);
  const app::ChartPicture picture = rig.picture(page);
  // At 300 dots per inch, half an inch free on every side with the layout's
  // own margin.
  CHECK(page.dpi == 300.0);
  CHECK(page.size == QSizeF{3100.0, 2350.0});
  const PdfReader pdf{made(page.paint(picture, {}))};

  const auto light = rig.style(PictureTheme::light);
  const auto dark = rig.style(PictureTheme::shown);
  REQUIRE(light.series_colors[0] != dark.series_colors[0]);
  CHECK(pdf.content().contains(stroked_with(light.series_colors[0])));
  CHECK(pdf.content().contains(stroked_with(light.series_colors[1])));
  CHECK_FALSE(pdf.content().contains(stroked_with(dark.series_colors[0])));

  // The observed line's strokes, laid end to end, are its points at quarters
  // of a dot.
  const QList<QPointF>& line =
      picture.panes.front().series.front().lines.front();
  REQUIRE(line.size() == 240);
  const QList<QPointF> stroked =
      first_curve(pdf.content(), stroked_with(light.series_colors[0]));
  REQUIRE(stroked.size() == line.size());
  for (qsizetype i = 0; i < line.size(); ++i) {
    CHECK(std::abs(stroked[i].x() - line[i].x()) <= 0.126);
    CHECK(std::abs(stroked[i].y() - line[i].y()) <= 0.126);
    CHECK(stroked[i].x() * 4.0 == std::round(stroked[i].x() * 4.0));
  }
  // The predicted line and its swatch are the only dashes: 4 and 3 widths of
  // 1.5 px, at 3.125 dots each.
  static const QRegularExpression dash{
      QStringLiteral(R"(\[18\.75\d* 14\.06\d* \]0 +d\n)")};
  CHECK(pdf.content().count(dash) == 2);
  CHECK(pdf.content().count(u'[') == 2 + pdf.content().count("[]0"));
}

TEST_CASE("a layer's style is in its lines and its swatch, in both formats",
          "[ui][chart_image]") {
  // Of an observed line, 2 px wide, at 3.125 dots each: its dashes, and those
  // of its swatch, of which two fit in 24 px.
  struct Case {
    view::LineStyle style;
    std::array<double, 2> line;
    std::array<double, 2> swatch;
  };
  constexpr double fit = 24.0 / 46.0;
  const Case c = GENERATE_COPY(Case{.style = view::LineStyle::long_dashes,
                                    .line = {62.5, 18.75},
                                    .swatch = {fit * 62.5, fit * 18.75}},
                               Case{.style = view::LineStyle::dotted,
                                    .line = {6.25, 12.5},
                                    .swatch = {6.25, 12.5}});
  ImageRig rig{compared(1, 2, view::SeriesRole::observed, tides_apart)
                   .with_line(c.style)};
  const PdfReader pdf{rig.file(ImageFormat::pdf)};
  static const QRegularExpression dash{
      QStringLiteral(R"(\[([\d.]+) ([\d.]+) \]0 +d\n)")};
  std::vector<std::array<double, 2>> dashes;
  for (const auto& found : dash.globalMatch(pdf.content())) {
    dashes.push_back(
        {found.captured(1).toDouble(), found.captured(2).toDouble()});
  }
  REQUIRE(dashes.size() == 2);
  for (const std::size_t i : {std::size_t{0}, std::size_t{1}}) {
    CAPTURE(i);
    CHECK(dashes[0].at(i) == Approx(c.line.at(i)).margin(0.01));
    CHECK(dashes[1].at(i) == Approx(c.swatch.at(i)).margin(0.01));
  }

  // The PNG is of the same picture.
  const app::ChartPage page = rig.page(ImageFormat::png);
  const app::ChartPicture picture = rig.picture(page);
  const app::PictureCurves& curves = picture.panes.front().series.front();
  CHECK(curves.pattern == view::pattern_of(c.style));
  CHECK(picture.legend.front().pattern == curves.pattern);
}

TEST_CASE("a PDF's page holds 8 panes, not 24", "[ui][chart_image]") {
  ImageRig rig{made_tide(1)};
  // Export says so (ImageExportError::no_room).
  rig.chart().set_content(panes_of_their_own(24), app::Reset{});
  CHECK(rig.picture(rig.page(ImageFormat::pdf)).panes.empty());
  rig.chart().set_content(panes_of_their_own(8), app::Reset{});
  CHECK(rig.picture(rig.page(ImageFormat::pdf)).panes.size() == 8);
}

// ---- For review -------------------------------------------------------------

TEST_CASE("Pictures of exported charts", "[ui][chart_image][screenshot]") {
  const QDir dir(QStringLiteral(MOV_SCREENSHOT_DIR));
  REQUIRE(dir.mkpath(QStringLiteral(".")));
  const auto save = [&dir](const QString& name, const QByteArray& bytes) {
    QFile file{dir.filePath(QStringLiteral("chart-image-") + name)};
    REQUIRE(file.open(QIODevice::WriteOnly));
    REQUIRE(file.write(bytes) == bytes.size());
    WARN("Picture: " << file.fileName().toStdString());
  };
  ImageRig gauge{recorded_gauge(), QStringLiteral("Pensacola"),
                 mov::test::ui::gauge_time};
  gauge.chart().setVisible(chart::gauge::residual, true);
  save(QStringLiteral("light.png"), gauge.file(ImageFormat::png));
  save(QStringLiteral("page.pdf"), gauge.file(ImageFormat::pdf));
  gauge.set_token("dark", true);
  save(QStringLiteral("dark.png"), gauge.file(ImageFormat::png));

  // Three runs, each in its line style.
  const auto lines = [&save](std::size_t days, const QString& name) {
    const app::ChartContent solid =
        compared(3, days, view::SeriesRole::observed, tides_apart);
    std::vector<app::ChartSeries> runs{solid.series().begin(),
                                       solid.series().end()};
    for (std::size_t i = 0; i < runs.size(); ++i) {
      runs[i].line = view::line_styles.at(i);
    }
    ImageRig rig{chart::content_of(std::move(runs))};
    save(name + QStringLiteral(".png"), rig.file(ImageFormat::png));
    save(name + QStringLiteral(".pdf"), rig.file(ImageFormat::pdf));
  };
  lines(3, QStringLiteral("line-styles"));
  lines(8, QStringLiteral("line-styles-8-days"));

  // A prediction too dense for dashes.
  ImageRig year{made_tide(365), QStringLiteral("A made tide"),
                chart::t0 + (24h * 400)};
  save(QStringLiteral("year.png"), year.file(ImageFormat::png));
  save(QStringLiteral("year.pdf"), year.file(ImageFormat::pdf));

  // Six stations, whose lines end close together; then each in its own pane.
  const auto tides = [](std::size_t slot, double hours) {
    const auto n = static_cast<double>(slot);
    return (0.3 + (0.12 * n)) * std::sin((hours / 1.977) - (0.35 * n));
  };
  ImageRig six{compared(6, 5, view::SeriesRole::observed, tides)};
  const app::PictureWords words{
      .title = QStringLiteral("Comparison of 6 stations"),
      .line = QStringLiteral("Water level · Observed"),
      .legend_notes = QStringList(6, QStringLiteral("NOAA CO-OPS · 8729840"))};
  const auto of_six = [&](ImageFormat format) {
    const app::ChartPage page = six.page(format);
    return made(page.paint(
        app::chart_picture(app::picture_inputs(
            six.chart(), must(six.chart().viewport()), words, page, chart::t0)),
        {}));
  };
  save(QStringLiteral("compare.png"), of_six(ImageFormat::png));
  save(QStringLiteral("compare.pdf"), of_six(ImageFormat::pdf));
  six.chart().expanded()->setActive(true);
  six.chart().expanded()->setStacked(true);
  save(QStringLiteral("compare-stacked.png"), of_six(ImageFormat::png));
  save(QStringLiteral("compare-stacked.pdf"), of_six(ImageFormat::pdf));
  six.set_token("dark", true);
  save(QStringLiteral("compare-stacked-dark.png"), of_six(ImageFormat::png));
  // Bands without dashes: the legend's blocks, for observed lines too.
  ImageRig dense{compared(6, 365, view::SeriesRole::observed, tides_apart)};
  save(QStringLiteral("compare-year.png"), dense.file(ImageFormat::png));
}

TEST_CASE("Six series in one pane as images", "[.][benchmark][chart_image]") {
  struct Load {
    std::string name;
    std::size_t days;
    view::SeriesRole role;
    Level level;
  };
  const Level noise = [](std::size_t slot, double hours) {
    const double wild =
        std::sin((hours * 12.9898) + static_cast<double>(slot)) * 43758.5453;
    return wild - std::floor(wild);
  };
  const Level plain_tides = [](std::size_t slot, double hours) {
    return static_cast<double>(slot) + (0.7 * std::sin(hours / 1.977));
  };
  const Load load =
      GENERATE_COPY(Load{.name = "a year of tides",
                         .days = 365,
                         .role = view::SeriesRole::observed,
                         .level = tides_apart},
                    Load{.name = "five years of tides",
                         .days = std::size_t{365} * 5,
                         .role = view::SeriesRole::observed,
                         .level = tides_apart},
                    Load{.name = "a year of noise over the whole pane",
                         .days = 365,
                         .role = view::SeriesRole::observed,
                         .level = noise},
                    // About as long as dashes show beside the letters' column
                    // (view::dashes_show); each is a single stroke.
                    Load{.name = "27 days of dashed predictions",
                         .days = 27,
                         .role = view::SeriesRole::predicted,
                         .level = plain_tides});
  ImageRig rig{compared(6, load.days, load.role, load.level)};
  for (const ImageFormat format : {ImageFormat::png, ImageFormat::pdf}) {
    const std::string name =
        load.name + (format == ImageFormat::png ? ", PNG" : ", PDF");
    const app::ChartPage page = rig.page(format);
    const app::ChartPicture picture = rig.picture(page);
    REQUIRE(picture.panes.size() == 1);
    const bool dashed = std::ranges::all_of(
        picture.panes.front().series, [](const app::PictureCurves& curves) {
          return curves.pattern == view::LinePattern::short_dashes;
        });
    CHECK(dashed == (load.role == view::SeriesRole::predicted));
    WARN(name << ": " << made(page.paint(picture, {})).size() << " bytes");
    BENCHMARK(name + ", laid out") { return rig.picture(page); };
    BENCHMARK(name + ", painted and encoded") {
      return page.paint(picture, {});
    };
  }
}
