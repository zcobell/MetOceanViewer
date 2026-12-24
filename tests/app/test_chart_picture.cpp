// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// chart_picture (mov/app/chart_picture.hpp; docs/chart-design.md §6.1,
// §6.4): the chart laid out for an image, with every text in its place.

#include <QLocale>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "chart_test_support.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/view/viewport.hpp"

namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using Catch::Approx;
using namespace mov::test::chart;

namespace {

[[nodiscard]] app::PictureInputs inputs(app::ChartContent content,
                                        std::vector<bool> visible,
                                        double scale = 1.0) {
  REQUIRE(content.span().has_value());
  const auto viewport =
      view::Viewport::make(*content.span(), content.smallest_step());
  return {.content = std::move(content),
          .visible = std::move(visible),
          .layout = app::PaneLayout::overlay,
          .viewport = viewport,
          .now = t0 + 96h,
          .size = QSizeF{1000.0 * scale, 700.0 * scale},
          .dpi = 96.0 * scale,
          .title = QStringLiteral("Port Neches"),
          .title_lines = {QStringLiteral("NOAA CO-OPS 8770475")},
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

TEST_CASE("a picture names its series in the legend",
          "[app][chart][chart_picture]") {
  const auto picture = app::chart_picture(
      inputs(content_from(gauge_specs()), {true, true, false}));
  REQUIRE(picture.legend.size() == 2);  // the hidden one is not in it
  CHECK(picture.legend[0].color == app::ChartColor{view::SeriesColor{0}});
  CHECK(picture.legend[0].observed);
  CHECK(picture.legend[1].predicted);
  CHECK(has_text(picture, QStringLiteral("Observed")));
  CHECK(has_text(picture, QStringLiteral("Predicted")));
  CHECK_FALSE(has_text(picture, QStringLiteral("Residual")));
  CHECK(picture.panes.size() == 1);
  // In compare a member's letter goes with its name.
  auto member = chart_series(gauge_specs()[0], station("8729840"));
  member.color = *view::CompareSlot::make(1);
  member.label = QStringLiteral("Sabine Pass");
  const auto compare = app::chart_picture(inputs(content_of({member}), {true}));
  CHECK(has_text(compare, QStringLiteral("B  Sabine Pass")));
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
  auto in =
      inputs(content_of({chart_series(gauge_specs()[0], station("8729840")),
                         chart_series(gauge_specs()[0], station("8735180")),
                         chart_series(gauge_specs()[0], station("8770475"))}),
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
  // Every series hidden: a title and an axis, no pane.
  in.visible = {false, false, false};
  CHECK(app::chart_picture(in).panes.empty());
}
