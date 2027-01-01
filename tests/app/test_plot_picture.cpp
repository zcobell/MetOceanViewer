// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The scatter plot of high-water marks laid out as an image: everything that
// the plot on the screen says, inside the page and not on each other.

#include <QList>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstddef>
#include <limits>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "hwm_fixtures.hpp"
#include "map_pointer_rig.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/app/hwm_legend.hpp"
#include "mov/app/hwm_plot_panel.hpp"
#include "mov/app/hwm_plot_types.hpp"
#include "mov/app/plot_picture.hpp"
#include "mov/app/to_list.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/test/must.hpp"

namespace app = mov::app;
namespace core = mov::core;
using app::PictureFont;
using app::PictureText;
using app::PlotLine;
using app::PlotPicture;
using mov::test::must;
using mov::test::app::add_marks;
using mov::test::app::observed_mark;
using mov::test::app::PointerRig;
using mov::test::app::spread_marks;

namespace {

/// 7 by 14 logical pixels a character.
[[nodiscard]] auto text_size(double scale) {
  return [scale](const QString& text, PictureFont) {
    return QSizeF{7.0 * static_cast<double>(text.size()), 14.0} * scale;
  };
}

/// A layer of marks and its plot, open, with the band and as laid out.
struct Rig : PointerRig {
  explicit Rig(std::vector<core::HighWaterMark> of = spread_marks())
      : id{add_marks(projects, QStringLiteral("Ivan"), std::move(of))} {
    plot.open(id);
    plot.setBand(2);
  }
  [[nodiscard]] app::PlotPictureInputs inputs(QSizeF logical,
                                              double scale = 2.0) const {
    return {.plot = must(plot.plotted()),
            .size = logical * scale,
            .dpi = scale * app::logical_dpi,
            .footer = QStringLiteral("made here"),
            .text_size = text_size(scale),
            .most_discs = std::numeric_limits<std::size_t>::max()};
  }
  app::HwmPlotPanel plot{projects, selection, hover, time};
  mov::view::LayerId id;
};

constexpr QSizeF usual{960.0, 720.0};

[[nodiscard]] QStringList texts_of(const PlotPicture& picture) {
  return app::to_list(picture.texts |
                      std::views::transform(&PictureText::text));
}

[[nodiscard]] QRectF box_of(const PictureText& text, double scale) {
  const QSizeF size = text_size(scale)(text.text, text.font);
  const double before = text.align == PictureText::Align::left ? 0.0
                        : text.align == PictureText::Align::right
                            ? size.width()
                            : size.width() / 2.0;
  return {text.at - QPointF{before, size.height() / 2.0}, size};
}

[[nodiscard]] qsizetype discs_in_plot(const PlotPicture& picture) {
  return std::ranges::count_if(
      picture.discs | std::views::transform(&app::PlotDiscs::centers) |
          std::views::join,
      [&](QPointF at) { return picture.plot.contains(at); });
}

[[nodiscard]] qsizetype lines_of_kind(const PlotPicture& picture,
                                      PlotLine::Kind kind) {
  return std::ranges::count(picture.lines, kind, &PlotLine::kind);
}

}  // namespace

TEST_CASE("the image of a plot says what the plot says",
          "[app][hwm_plot][image]") {
  const Rig rig;
  const PlotPicture picture = must(app::plot_picture(rig.inputs(usual)));
  const QStringList texts = texts_of(picture);
  const app::HwmPlotShown shown = must(rig.plot.plotted()).shown;
  INFO(texts.join(QStringLiteral(" | ")).toStdString());
  CHECK(picture.title == QStringLiteral("Ivan"));
  CHECK(picture.scale == 2.0);
  CHECK(texts.contains(shown.title));
  CHECK(texts.contains(shown.facts));
  CHECK(texts.contains(shown.keys.regression));
  CHECK(shown.keys.regression.startsWith(QStringLiteral("Regression, y = ")));
  CHECK(texts.contains(QStringLiteral("Modeled = observed")));
  CHECK(texts.contains(QStringLiteral("Average error ± 2 σ")));
  CHECK(texts.contains(QStringLiteral("Observed")));
  CHECK(texts.contains(QStringLiteral("Modeled")));
  CHECK(texts.contains(QStringLiteral("Modeled − observed")));
  CHECK(texts.contains(QStringLiteral("made here")));
  CHECK(texts.count(QStringLiteral("m")) == 2);
  for (const app::HwmStatistic& row : shown.statistics) {
    CAPTURE(row.label.toStdString());
    CHECK(texts.contains(row.label));
    CHECK(texts.contains(row.value));
  }
  CHECK(shown.classes.size() == 8);
  for (const app::HwmLegendRow& row : shown.classes) {
    CAPTURE(row.range.toStdString());
    CHECK(texts.contains(row.range));
  }
}

TEST_CASE("the image of a plot has its marks, lines and band",
          "[app][hwm_plot][image]") {
  Rig rig;
  const PlotPicture with = must(app::plot_picture(rig.inputs(usual)));
  CHECK(with.plot.width() == with.plot.height());
  // Four of the five marks are wet; and eight classes stand beside the plot.
  CHECK(discs_in_plot(with) == 4);
  CHECK(with.discs.size() == 16);
  // One in the plot, one before its meaning.
  CHECK(with.bands.size() == 2);
  CHECK(lines_of_kind(with, PlotLine::Kind::regression) == 2);
  CHECK(lines_of_kind(with, PlotLine::Kind::agreement) == 2);
  CHECK(lines_of_kind(with, PlotLine::Kind::band_limit) == 4);
  const auto agreement =
      std::ranges::find(with.lines, PlotLine::Kind::agreement, &PlotLine::kind);
  CHECK(agreement->line.p1() == with.plot.bottomLeft());
  CHECK(agreement->line.p2() == with.plot.topRight());

  rig.plot.setBand(0);
  const PlotPicture without = must(app::plot_picture(rig.inputs(usual)));
  CHECK(without.bands.empty());
  CHECK(lines_of_kind(without, PlotLine::Kind::band_limit) == 0);
  CHECK_FALSE(
      texts_of(without).join(u' ').contains(QStringLiteral("Average error ±")));
}

TEST_CASE("a mark is where its heights are on the axes",
          "[app][hwm_plot][image]") {
  const Rig rig{{observed_mark(1.0, 3.0), observed_mark(2.0, 2.0),
                 observed_mark(3.0, 1.0)}};
  const PlotPicture picture = must(app::plot_picture(rig.inputs(usual)));
  const mov::view::HwmAxes& axes = must(rig.plot.plotted()).content.axes;
  const auto at = must(axes.place(observed_mark(1.0, 3.0)));
  const QPointF expected{
      picture.plot.left() + (at.across * picture.plot.width()),
      picture.plot.bottom() - (at.up * picture.plot.height())};
  // No other mark is near, for which its disc could stand.
  CHECK(std::ranges::any_of(
      picture.discs | std::views::transform(&app::PlotDiscs::centers) |
          std::views::join,
      [&](QPointF center) {
        return (center - expected).manhattanLength() < 1e-6;
      }));
}

TEST_CASE("why there is no regression is in the image too, to its last word",
          "[app][hwm_plot][image]") {
  // One wet mark; and two that were observed at one height, which takes more
  // than the column's width to say.
  const std::vector<core::HighWaterMark> marks =
      GENERATE(std::vector{observed_mark(1.0, 1.5)},
               std::vector{observed_mark(1.0, 1.5), observed_mark(1.0, 1.7)});
  Rig rig{marks};
  rig.plot.setThroughZero(false);
  REQUIRE_FALSE(rig.plot.problem().isEmpty());
  const PlotPicture picture = must(app::plot_picture(rig.inputs(usual)));
  CHECK(lines_of_kind(picture, PlotLine::Kind::regression) == 0);
  const QStringList texts = texts_of(picture);
  INFO(texts.join(QStringLiteral(" | ")).toStdString());
  CHECK(texts.join(u' ').contains(rig.plot.problem()));
}

TEST_CASE("nothing in the image of a plot is outside it or on another text",
          "[app][hwm_plot][image]") {
  const Rig rig;
  // A PNG's, and the sheets of paper.
  const QSizeF logical =
      GENERATE(usual, QSizeF{993.0, 753.0}, QSizeF{1059.0, 730.0});
  const double scale = GENERATE(2.0, 3.125);
  CAPTURE(logical.width(), scale);
  app::PlotPictureInputs in = rig.inputs(logical, scale);
  if (GENERATE(false, true)) {
    in.plot.shown.title = QStringLiteral("a long name ").repeated(40);
  }
  const PlotPicture picture = must(app::plot_picture(in));
  const QRectF page{QPointF{}, picture.size};
  CHECK(page.contains(picture.plot));
  const std::vector<QRectF> boxes = core::to_vector(
      picture.texts | std::views::transform([scale](const PictureText& text) {
        return box_of(text, scale);
      }));
  for (std::size_t i = 0; i < boxes.size(); ++i) {
    CAPTURE(picture.texts[i].text.toStdString());
    CHECK(page.contains(boxes[i]));
    for (std::size_t j = 0; j < i; ++j) {
      CAPTURE(picture.texts[j].text.toStdString());
      // What touches does not overlap.
      CHECK_FALSE(boxes[i].adjusted(0.5, 0.5, -0.5, -0.5).intersects(boxes[j]));
    }
  }
  CHECK(std::ranges::all_of(picture.bars, [&](const app::PlotBar& bar) {
    return page.contains(bar.box) and not picture.plot.intersects(bar.box);
  }));
}

TEST_CASE("a page without room for a plot has no picture",
          "[app][hwm_plot][image]") {
  const Rig rig;
  const QSizeF logical = GENERATE(QSizeF{0.0, 0.0}, QSizeF{300.0, 720.0},
                                  QSizeF{960.0, 120.0}, QSizeF{-1.0, -1.0});
  CHECK_FALSE(app::plot_picture(rig.inputs(logical)));
}

TEST_CASE("marks that lie on each other are one disc of the image",
          "[app][hwm_plot][image]") {
  std::vector<core::HighWaterMark> marks(10000, observed_mark(2.0, 2.1));
  marks.push_back(observed_mark(1.0, 1.1));
  const Rig rig{std::move(marks)};
  const PlotPicture picture = must(app::plot_picture(rig.inputs(usual)));
  CHECK(discs_in_plot(picture) == 2);
  // Every one is counted.
  CHECK(texts_of(picture).join(u' ').contains(QStringLiteral("10,001")));
}

TEST_CASE("a page takes no more discs than it may", "[app][hwm_plot][image]") {
  // 10,000 marks, scattered evenly.
  const Rig rig{core::to_vector(
      std::views::iota(0, 10000) | std::views::transform([](int i) {
        const int row = i / 100;
        return observed_mark(0.05 * row, 0.05 * (i % 100));
      }))};
  app::PlotPictureInputs in = rig.inputs(usual);
  CHECK(discs_in_plot(must(app::plot_picture(in))) == 10000);

  in.most_discs = 1000;
  const PlotPicture fewer = must(app::plot_picture(in));
  const qsizetype discs = discs_in_plot(fewer);
  CHECK(discs <= 1000);
  // Not many fewer than there may be.
  CHECK(discs >= 500);
  CHECK(texts_of(fewer).join(u' ').contains(QStringLiteral("10,000")));

  in.most_discs = 0;
  CHECK(app::plot_picture(in));
}
