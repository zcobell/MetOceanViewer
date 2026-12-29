// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// chart_picture (mov/app/chart_picture.hpp; docs/chart-design.md §6.1,
// §6.4): the chart laid out for an image, with every text in its place.

#include <QLineF>
#include <QLocale>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "chart_test_support.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/test/must.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/letter_column.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/viewport.hpp"

namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using Catch::Approx;
using namespace mov::test::chart;

namespace {

using Shape = app::PictureSwatch::Shape;

[[nodiscard]] app::PictureInputs inputs(app::ChartContent content,
                                        std::vector<bool> visible,
                                        double scale = 1.0) {
  const auto viewport = view::Viewport::make(mov::test::must(content.span()),
                                             content.smallest_step());
  return {.content = std::move(content),
          .visible = std::move(visible),
          .layout = app::PaneLayout::overlay,
          .viewport = viewport,
          .now = t0 + 96h,
          .size = QSizeF{1000.0 * scale, 700.0 * scale},
          .max_height = 700.0 * scale,
          .dpi = 96.0 * scale,
          .min_dashed_swing_px = view::min_dashed_swing_px,
          .title = QStringLiteral("Port Neches"),
          .title_lines = {QStringLiteral("NOAA CO-OPS 8770475")},
          .footer = QStringLiteral("MetOceanViewer"),
          .text_size =
              [scale](const QString& text, app::PictureFont) {
                return QSizeF{7.0 * scale * static_cast<double>(text.size()),
                              14.0 * scale};
              },
          .locale = QLocale{QLocale::English, QLocale::UnitedStates}};
}

[[nodiscard]] QRectF box(const app::PictureText& text, double scale = 1.0) {
  const QSizeF size{7.0 * scale * static_cast<double>(text.text.size()),
                    14.0 * scale};
  const double left = text.align == app::PictureText::Align::left ? 0.0
                      : text.align == app::PictureText::Align::right
                          ? size.width()
                          : size.width() / 2.0;
  return {QPointF{text.at.x() - left, text.at.y() - (size.height() / 2.0)},
          size};
}

[[nodiscard]] bool has_text(const app::ChartPicture& picture,
                            const QString& wanted) {
  return std::ranges::contains(picture.texts, wanted, &app::PictureText::text);
}

}  // namespace

TEST_CASE("a picture places everything on the page, apart",
          "[app][chart][chart_picture]") {
  const auto picture = app::chart_picture(
      inputs(content_from(gauge_specs()), {true, true, true}));
  const QRectF page{QPointF{}, picture.size};
  REQUIRE(picture.panes.size() == 2);
  const QRectF& first = picture.panes[0].plot;
  const QRectF& second = picture.panes[1].plot;
  CHECK(page.contains(first));
  CHECK(page.contains(second));
  CHECK(first.bottom() < second.top());
  CHECK(first.left() == second.left());
  CHECK(first.right() == second.right());
  CHECK(first.height() == Approx(2.0 * second.height()));

  bool inside = true;
  int touching = 0;
  for (std::size_t i = 0; i < picture.texts.size(); ++i) {
    const QRectF text = box(picture.texts[i]);
    inside = inside and page.contains(text);
    for (const app::PicturePane& pane : picture.panes) {
      touching += text.intersects(pane.plot) ? 1 : 0;
    }
    for (std::size_t j = i + 1; j < picture.texts.size(); ++j) {
      touching += text.intersects(box(picture.texts[j])) ? 1 : 0;
    }
  }
  CHECK(inside);
  CHECK(touching == 0);

  CHECK(has_text(picture, QStringLiteral("Port Neches")));
  CHECK(has_text(picture, QStringLiteral("NOAA CO-OPS 8770475")));
  CHECK(has_text(picture, QStringLiteral("Water level (m above MLLW)")));
  CHECK(has_text(picture, QStringLiteral("Residual (m)")));
  CHECK(has_text(picture, QStringLiteral("CST")));
  CHECK(has_text(picture, QStringLiteral("Dec 20")));
}

TEST_CASE("a picture's curves are the samples, at its own width",
          "[app][chart][chart_picture]") {
  const auto picture = app::chart_picture(
      inputs(content_from({{.step = 1h,
                            .count = 25,
                            .sample =
                                [](std::size_t i) {
                                  return core::finite_or_missing(
                                      static_cast<double>(i));
                                }}}),
             {true}));
  REQUIRE(picture.panes.size() == 1);
  const app::PicturePane& pane = picture.panes.front();
  REQUIRE(pane.series.size() == 1);
  REQUIRE(pane.series.front().lines.size() == 1);
  const auto& line = pane.series.front().lines.front();
  REQUIRE(line.size() == 25);  // far fewer than the columns: every sample
  CHECK(line.front().x() == Approx(pane.plot.left()));
  // The last sample is a millisecond before the span's end.
  CHECK(line.back().x() == Approx(pane.plot.right()).margin(0.01));
  // Upwards on the page, inside the padded range.
  CHECK(line.front().y() < pane.plot.bottom());
  CHECK(line.back().y() > pane.plot.top());
  CHECK(line.back().y() < line.front().y());
  CHECK(line[12].y() == Approx((line.front().y() + line.back().y()) / 2.0));
}

TEST_CASE("a zoomed picture's curves stand on its axes",
          "[app][chart][chart_picture]") {
  // Hourly, sample i valued i, from the 6th hour to the 18th.
  auto in = inputs(content_from({{.step = 1h,
                                  .count = 25,
                                  .sample =
                                      [](std::size_t i) {
                                        return core::finite_or_missing(
                                            static_cast<double>(i));
                                      }}}),
                   {true});
  in.viewport = in.viewport.zoomed(t0 + 12h, 0.5);
  const auto picture = app::chart_picture(in);
  REQUIRE(picture.panes.size() == 1);
  const app::PicturePane& pane = picture.panes.front();
  const auto& line = pane.series.front().lines.front();
  const auto point_of = [&line](int hour) { return line.at(hour - 5); };
  REQUIRE(line.size() == 15);  // with a sample past either edge

  const auto text = [&picture](const QString& wanted) {
    const auto at =
        std::ranges::find(picture.texts, wanted, &app::PictureText::text);
    REQUIRE(at != picture.texts.end());
    return at->at;
  };
  // 09:00 and its rule stand under the ninth sample.
  const double nine = text(QStringLiteral("09:00")).x();
  CHECK(point_of(9).x() == Approx(nine));
  CHECK(std::ranges::any_of(picture.rules, [nine](const app::PictureRule& r) {
    return r.ink == app::PictureInk::grid and r.line.p1().x() == nine and
           r.line.p2().x() == nine;
  }));
  // The value label "10" stands beside the tenth, higher than "8".
  CHECK(point_of(10).y() == Approx(text(QStringLiteral("10")).y()));
  CHECK(text(QStringLiteral("10")).y() < text(QStringLiteral("8")).y());
}

TEST_CASE("a picture's points stay within reach of their pane",
          "[app][chart][chart_picture]") {
  // The 5th hour's sample is just outside the window, whose own values the
  // pane is fitted to.
  const double far = GENERATE(1e300, -1e300, 1.7e308);
  CAPTURE(far);
  const auto picture_with = [](double fifth) {
    auto in = inputs(
        content_from({{.step = 1h,
                       .count = 25,
                       .sample =
                           [fifth](std::size_t i) {
                             return core::finite_or_missing(
                                 i == 5 ? fifth : static_cast<double>(i));
                           }}}),
        {true});
    in.viewport = in.viewport.zoomed(t0 + 12h, 0.5);
    return app::chart_picture(in);
  };
  const auto picture = picture_with(far);
  const app::PicturePane& pane = picture.panes.front();
  const auto& line = pane.series.front().lines.front();
  REQUIRE(line.size() == 15);
  CHECK(line.front().y() ==
        Approx(far > 0.0 ? pane.plot.top() - 1e6 : pane.plot.bottom() + 1e6));
  // The others stand where they do beside a common neighbor.
  const auto common = picture_with(5.0);
  CHECK(line.sliced(1) ==
        common.panes.front().series.front().lines.front().sliced(1));
}

TEST_CASE("a picture's time labels never touch",
          "[app][chart][chart_picture]") {
  // At every zoom around a repeated hour told apart by offsets, whose labels
  // are the widest: Moscow's clocks went from MSK to MSK in October 2014.
  const core::Time change{
      std::chrono::sys_days{std::chrono::year{2014} / 10 / 25} + 22h};
  const QTimeZone moscow{QByteArrayLiteral("Europe/Moscow")};
  REQUIRE(moscow.isValid());
  const auto touching = [](const app::ChartPicture& picture) {
    int count = 0;
    for (std::size_t i = 0; i < picture.texts.size(); ++i) {
      for (std::size_t j = i + 1; j < picture.texts.size(); ++j) {
        count += box(picture.texts[i]).intersects(box(picture.texts[j]));
      }
    }
    return count;
  };
  auto in =
      inputs(content_of({chart_series({.begin = change - 24h, .count = 481},
                                      station("8729840"))},
                        std::nullopt, moscow),
             {true});
  const auto whole = in.viewport;
  bool offsets_shown = false;
  for (const double factor : {1.0, 0.5, 0.25, 0.1}) {
    in.viewport = whole.zoomed(change, factor);
    const auto picture = app::chart_picture(in);
    CHECK(touching(picture) == 0);
    offsets_shown = offsets_shown or
                    std::ranges::any_of(picture.texts, [](const auto& text) {
                      return text.text.contains(QStringLiteral("UTC"));
                    });
  }
  CHECK(offsets_shown);
}

TEST_CASE("a picture's time labels take the room of their own kind",
          "[app][chart][chart_picture]") {
  // Three days, 7 px a letter: "00:00" and "Dec 20" fit every six hours, and
  // "Dec 2026" too wide to do so changes nothing.
  auto in = inputs(content_from(gauge_specs()), {true, true, false});
  in.text_size = [](const QString& text, app::PictureFont font) {
    const bool month = text.size() == 8 and font == app::PictureFont::strong;
    return QSizeF{month ? 200.0 : 7.0 * static_cast<double>(text.size()), 14.0};
  };
  const auto picture = app::chart_picture(in);
  CHECK(has_text(picture, QStringLiteral("06:00")));
  CHECK(has_text(picture, QStringLiteral("Dec 20")));
}

TEST_CASE("a picture says why a pane is empty", "[app][chart][chart_picture]") {
  auto specs = gauge_specs();
  specs[gauge::observed].sample = all_missing();
  auto in = inputs(content_from({specs[gauge::observed]}), {true});
  CHECK(has_text(app::chart_picture(in),
                 QStringLiteral("No values in this range")));
  in.viewport = in.viewport.zoomed(t0, 0.5);
  CHECK(has_text(app::chart_picture(in), QStringLiteral("No values here")));
}

TEST_CASE("a picture dashes a predicted line at any resolution as a chart does",
          "[app][chart][chart_picture]") {
  const double scale = GENERATE(1.0, 3.125);
  CAPTURE(scale);
  auto in = inputs(content_from({hourly_tide(60)}), {true}, scale);
  const auto dashed = [&in] {
    const auto picture = app::chart_picture(in);
    REQUIRE(picture.panes.size() == 1);
    const auto in_pane = picture.panes.front().series.front().pattern;
    const bool is_dashed = in_pane == view::LinePattern::short_dashes;
    // The swatch shows what the pane does.
    CHECK(picture.legend.front().pattern == in_pane);
    CHECK(picture.legend.front().shape ==
          (is_dashed ? Shape::line : Shape::block));
    return is_dashed;
  };
  // About 900 px of 1,440 hours: 4 a swing, then 16.
  CHECK_FALSE(dashed());
  in.viewport = in.viewport.zoomed(t0, 0.25);
  CHECK(dashed());
}

TEST_CASE("a picture's legend has blocks for the pane of a solid prediction",
          "[app][chart][chart_picture]") {
  // Sixty days: the observed line and the predicted one are bands there. The
  // residual, in a pane of its own, rises once: a line.
  auto observed = hourly_tide(60);
  observed.role = view::SeriesRole::observed;
  observed.quantity = core::Quantity::water_level;
  auto residual = gauge_specs()[gauge::residual];
  residual.count = 60 * 240;
  residual.sample = [](std::size_t i) {
    return core::finite_or_missing(static_cast<double>(i) / 14400.0);
  };
  auto in = inputs(content_from({observed, hourly_tide(60), residual}),
                   {true, true, true});
  const auto shapes = [&in] {
    const auto picture = app::chart_picture(in);
    REQUIRE(picture.legend.size() == 3);
    return std::vector<Shape>{picture.legend[0].shape, picture.legend[1].shape,
                              picture.legend[2].shape};
  };
  CHECK(shapes() ==
        std::vector<Shape>{Shape::block, Shape::block, Shape::line});
  // An observed line alone is a band too.
  in.visible = {true, false, true};
  CHECK(app::chart_picture(in).legend.front().shape == Shape::block);
  in.visible = {true, true, true};
  in.viewport = in.viewport.zoomed(t0, 0.1);
  CHECK(shapes() == std::vector<Shape>{Shape::line, Shape::line, Shape::line});
  CHECK(app::chart_picture(in).legend[1].pattern ==
        view::LinePattern::short_dashes);
}

TEST_CASE("a picture's swatch has the pattern that its line has there",
          "[app][chart][chart_picture]") {
  auto observed = hourly_tide(60);
  observed.role = view::SeriesRole::observed;
  observed.quantity = core::Quantity::water_level;
  const view::LineStyle style =
      GENERATE(view::LineStyle::long_dashes, view::LineStyle::dotted);
  auto in = inputs(content_from({observed}).with_line(style), {true});
  const auto pattern = [&in] {
    const auto picture = app::chart_picture(in);
    const auto drawn = picture.panes.front().series.front().pattern;
    CHECK(picture.legend.front().pattern == drawn);
    return drawn;
  };
  CHECK(pattern() == view::LinePattern::solid);
  in.viewport = in.viewport.zoomed(t0, 0.1);
  CHECK(pattern() == view::pattern_of(style));
}

TEST_CASE("a picture names its series in the legend",
          "[app][chart][chart_picture]") {
  const auto picture = app::chart_picture(
      inputs(content_from(gauge_specs()), {true, true, false}));
  REQUIRE(picture.legend.size() == 2);  // the hidden one is not in it
  CHECK(picture.legend[0].color == app::ChartColor{view::SeriesColor{0}});
  CHECK(picture.legend[0].observed);
  CHECK(picture.legend[0].shape == Shape::line);
  CHECK(picture.legend[0].pattern == view::LinePattern::solid);
  CHECK(picture.legend[1].shape == Shape::line);
  CHECK(picture.legend[1].pattern == view::LinePattern::short_dashes);
  CHECK(has_text(picture, QStringLiteral("Observed")));
  CHECK(has_text(picture, QStringLiteral("Predicted")));
  CHECK_FALSE(has_text(picture, QStringLiteral("Residual")));
  CHECK(picture.panes.size() == 1);
  // In compare a member's letter goes with its name.
  auto member =
      chart_series(gauge_specs()[gauge::observed], station("8729840"));
  member.color = mov::test::must(view::CompareSlot::make(1));
  member.label = QStringLiteral("Sabine Pass");
  const auto compare = app::chart_picture(inputs(content_of({member}), {true}));
  CHECK(has_text(compare, QStringLiteral("B  Sabine Pass")));
}

TEST_CASE("a picture's legend says which series has nothing in its window",
          "[app][chart][chart_picture]") {
  // Hours 0 to 4 beside 0 to 24, seen from the 12th on.
  const auto hours = [](std::size_t count) {
    return mov::test::chart::SeriesSpec{
        .step = 1h, .count = count, .sample = [](std::size_t) {
          return core::finite_or_missing(1.0);
        }};
  };
  auto in = inputs(content_from({hours(5), hours(25)}), {true, true});
  in.viewport = in.viewport.zoomed(t0 + 18h, 0.5);
  const QString ends = QStringLiteral(" · no data in this window");
  const auto said = [&ends](const app::ChartPicture& picture) {
    return std::ranges::count_if(picture.texts,
                                 [&ends](const app::PictureText& text) {
                                   return text.text.endsWith(ends);
                                 });
  };
  CHECK(said(app::chart_picture(in)) == 1);
  // A name that has no room gives way to it.
  in.legend_notes = {QString(300, u'x'), QString{}};
  CHECK(said(app::chart_picture(in)) == 1);
  in.viewport = in.viewport.zoomed(t0 + 12h, 10.0);
  CHECK(said(app::chart_picture(in)) == 0);
}

TEST_CASE("a picture's legend adds a series' note to its name",
          "[app][chart][chart_picture]") {
  auto member =
      chart_series(gauge_specs()[gauge::observed], station("8729840"));
  member.color = mov::test::must(view::CompareSlot::make(1));
  member.label = QStringLiteral("Sabine Pass");
  auto in = inputs(content_of({member, member}), {true, true});
  in.legend_notes = {QStringLiteral("NOAA CO-OPS · 8770570")};
  const auto picture = app::chart_picture(in);
  CHECK(has_text(picture,
                 QStringLiteral("B  Sabine Pass · NOAA CO-OPS · 8770570")));
  CHECK(has_text(picture, QStringLiteral("B  Sabine Pass")));
}

TEST_CASE("a picture has a compared station's letter at its line's end",
          "[app][chart][chart_picture]") {
  // At twice the size, everything is twice as large, the discs' room too.
  const double scale = GENERATE(1.0, 2.0);
  std::vector<app::ChartSeries> members;
  for (const std::size_t i : {std::size_t{0}, std::size_t{1}, std::size_t{2}}) {
    // The first two end a hair apart, the third in the middle of the window.
    members.push_back(
        chart_series({.step = 1h,
                      .count = std::size_t{i == 2 ? 13U : 25U},
                      .sample =
                          [i](std::size_t) {
                            return core::finite_or_missing(
                                i == 2 ? 5.0 : 0.01 * static_cast<double>(i));
                          },
                      .datum = core::VerticalDatum::mllw},
                     station(std::to_string(8729840 + i))));
    members.back().color = mov::test::must(view::CompareSlot::make(i));
  }
  const auto picture = app::chart_picture(
      inputs(content_of(std::move(members)), {true, true, true}, scale));
  REQUIRE(picture.panes.size() == 1);
  const QRectF& plot = picture.panes.front().plot;
  REQUIRE(picture.letters.size() == 3);
  const double radius = scale * view::letter_disc_px / 2.0;
  for (const app::PictureLetter& l : picture.letters) {
    // Right of the plot and on the page.
    CHECK(l.center.x() - radius > plot.right());
    CHECK(l.center.x() + radius ==
          Approx(plot.right() + (scale * view::letter_column_px)));
    CHECK(l.center.x() + radius < picture.size.width());
    CHECK(l.center.y() - radius >= plot.top());
    CHECK(l.center.y() + radius <= plot.bottom());
  }
  CHECK(picture.letters[1].color.letter() == QStringLiteral("B"));
  CHECK(
      std::abs(picture.letters[0].center.y() - picture.letters[1].center.y()) ==
      Approx(scale * view::letter_spacing_px));
  // From the line's last point to the disc's edge.
  const QLineF leader = mov::test::must(picture.letters[0].leader);
  CHECK(leader.p1() == picture.panes[0].series[0].lines.back().back());
  CHECK(leader.p2().x() == Approx(picture.letters[0].center.x() - radius));
  CHECK(leader.p2().y() == Approx(picture.letters[0].center.y()));
  CHECK_FALSE(picture.letters[2].leader.has_value());

  // One station's chart has none, and its plot the room.
  const auto alone = app::chart_picture(
      inputs(content_from(gauge_specs()), {true, true, false}, scale));
  CHECK(alone.letters.empty());
  CHECK(alone.panes[0].plot.right() > plot.right());
}

TEST_CASE("a picture marks now when the window holds it",
          "[app][chart][chart_picture]") {
  auto in = inputs(content_from(gauge_specs(), range(t0, t0 + 96h)),
                   {true, true, false});
  const auto now_lines = [](const app::ChartPicture& picture) {
    return std::ranges::count(picture.rules, app::PictureInk::now,
                              &app::PictureRule::ink);
  };
  in.now = t0 + 48h;
  const auto during = app::chart_picture(in);
  REQUIRE(now_lines(during) == 1);
  const auto rule = *std::ranges::find(during.rules, app::PictureInk::now,
                                       &app::PictureRule::ink);
  const QRectF& plot = during.panes.front().plot;
  CHECK(rule.line.p1().x() == Approx(plot.center().x()));
  CHECK(has_text(during, QStringLiteral("Now")));
  in.now = t0 + 100h;
  const auto after = app::chart_picture(in);
  CHECK(now_lines(after) == 0);
  CHECK_FALSE(has_text(after, QStringLiteral("Now")));
}

TEST_CASE("a picture scales with its resolution",
          "[app][chart][chart_picture]") {
  const auto one = app::chart_picture(
      inputs(content_from(gauge_specs()), {true, true, true}));
  const auto four = app::chart_picture(
      inputs(content_from(gauge_specs()), {true, true, true}, 4.0));
  CHECK(four.scale == 4.0);
  REQUIRE(four.panes.size() == one.panes.size());
  CHECK(four.panes[0].plot.width() == Approx(4.0 * one.panes[0].plot.width()));
  REQUIRE(four.texts.size() == one.texts.size());
  CHECK(four.texts.back().at.x() == Approx(4.0 * one.texts.back().at.x()));
}

TEST_CASE("a picture's stacked panes are equally tall",
          "[app][chart][chart_picture]") {
  auto in = inputs(
      content_of(
          {chart_series(gauge_specs()[gauge::observed], station("8729840")),
           chart_series(gauge_specs()[gauge::observed], station("8735180")),
           chart_series(gauge_specs()[gauge::observed], station("8770475"))}),
      {true, true, true});
  CHECK(app::chart_picture(in).panes.size() == 1);
  in.layout = app::PaneLayout::stacked;
  const auto picture = app::chart_picture(in);
  REQUIRE(picture.panes.size() == 3);
  CHECK(picture.panes[1].plot.height() ==
        Approx(picture.panes[0].plot.height()));
  CHECK(picture.panes[2].plot.height() ==
        Approx(picture.panes[0].plot.height()));
}

TEST_CASE("a picture's footer stands at its foot, clear of the chart",
          "[app][chart][chart_picture]") {
  auto in = inputs(content_from(gauge_specs()), {true, true, true});
  const auto picture = app::chart_picture(in);
  const app::PictureText& footer = picture.texts.back();
  REQUIRE(footer.text == QStringLiteral("MetOceanViewer"));
  CHECK(box(footer).bottom() < picture.size.height());
  CHECK(box(footer).top() > picture.size.height() - 40.0);
  // Without one the panes have its room.
  in.footer = QString{};
  CHECK(app::chart_picture(in).panes.back().plot.bottom() >
        picture.panes.back().plot.bottom());
}

TEST_CASE("a picture cuts a text that is wider than it",
          "[app][chart][chart_picture]") {
  auto in = inputs(content_from(gauge_specs()), {true, true, false});
  const auto title_of = [&in](const QString& title) {
    in.title = title;
    const auto picture = app::chart_picture(in);
    CHECK(picture.title == title);  // a document's: whole
    CHECK(box(picture.texts.front()).right() <= picture.size.width() - 16.0);
    return picture.texts.front().text;
  };
  // 968 px between the margins, 7 px a letter.
  CHECK(title_of(QString(138, u'a')) == QString(138, u'a'));
  CHECK(title_of(QString(139, u'a')) == QString(137, u'a') + u'…');
  // Between characters, not inside one, and no space before the mark.
  CHECK(title_of(QString(136, u'a') + QStringLiteral("🌊🌊")) ==
        QString(136, u'a') + u'…');
  CHECK(title_of(QString(136, u'a') + QStringLiteral(" bbbb")) ==
        QString(136, u'a') + u'…');
  // A series' name in the legend too.
  auto member = chart_series(gauge_specs()[0], station("8729840"));
  member.label = QString(500, u'b');
  const auto picture = app::chart_picture(inputs(content_of({member}), {true}));
  for (const app::PictureText& text : picture.texts) {
    CHECK(box(text).right() <= picture.size.width());
  }
}

TEST_CASE("a picture cuts a stacked pane's station, never its unit",
          "[app][chart][chart_picture]") {
  auto member =
      chart_series(gauge_specs()[gauge::observed], station("8729840"));
  member.color = mov::test::must(view::CompareSlot::make(0));
  const auto title_of = [&member](const QString& name) {
    member.label = name;
    auto in = inputs(content_of({member}), {true});
    in.layout = app::PaneLayout::stacked;
    const auto picture = app::chart_picture(in);
    const auto title = std::ranges::find(
        picture.texts, app::PictureFont::strong, &app::PictureText::font);
    REQUIRE(title != picture.texts.end());
    CHECK(box(*title).right() <= picture.size.width() - 16.0);
    return title->text;
  };
  CHECK(title_of(QStringLiteral("Pensacola")) ==
        QStringLiteral("A · Pensacola (m above MLLW)"));
  // 138 letters fit: 4 before the name, 15 after it.
  const QString unit = QStringLiteral(" (m above MLLW)");
  CHECK(title_of(QString(119, u'b')) ==
        QStringLiteral("A · ") + QString(119, u'b') + unit);
  CHECK(title_of(QString(120, u'b')) ==
        QStringLiteral("A · ") + QString(118, u'b') + u'…' + unit);
}

TEST_CASE("a picture is total", "[app][chart][chart_picture]") {
  auto in = inputs(content_from(gauge_specs()), {true, true, true});
  for (const QSizeF size : {QSizeF{0.0, 0.0}, QSizeF{-5.0, 100.0},
                            QSizeF{60.0, 2000.0}, QSizeF{2000.0, 40.0}}) {
    in.size = size;
    const auto picture = app::chart_picture(in);
    CHECK(std::ranges::all_of(
        picture.panes, [](const auto& pane) { return pane.series.empty(); }));
  }
  in.size = {1000.0, 700.0};
  in.dpi = 0.0;
  CHECK(app::chart_picture(in).scale == 1.0);
  // Every series hidden: the title alone, no pane and no axis.
  in.visible = {false, false, false};
  CHECK(app::chart_picture(in).panes.empty());
}

TEST_CASE("a legend of many rows makes a picture higher, up to its limit",
          "[app][chart][image]") {
  std::vector<app::ChartSeries> series;
  for (std::size_t i = 0; i < 20; ++i) {
    auto one = chart_series({.count = 24}, station("8729840"));
    one.label = QStringLiteral("a name of a series, number %1").arg(i, 40);
    series.push_back(std::move(one));
  }
  auto in = inputs(content_of(std::move(series)), std::vector<bool>(20, true));
  const auto fixed = app::chart_picture(in);
  CHECK(fixed.size == in.size);
  in.max_height = 5000.0;
  const auto higher = app::chart_picture(in);
  // Two of 70 letters and more do not fit in one row of 1,000.
  CHECK(higher.size == QSizeF{1000.0, 700.0 + (19.0 * (14.0 + 6.0))});
  REQUIRE(higher.panes.size() == 1);
  // The pane has the room it has under one row, and the footer is at the foot.
  in.visible.assign(20, false);
  in.visible.front() = true;
  CHECK(higher.panes.front().plot.height() ==
        Approx(app::chart_picture(in).panes.front().plot.height()));
  CHECK(higher.texts.back().at.y() > higher.size.height() - 40.0);
  in.visible.assign(20, true);
  in.max_height = 750.0;
  CHECK(app::chart_picture(in).size.height() == 750.0);
}
