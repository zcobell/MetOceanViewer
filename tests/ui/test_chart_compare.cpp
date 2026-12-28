// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What a chart of compared stations has beside a station's own
// (src/ui/qml/chart/ChartView.qml, docs/chart-design.md §7.3): the letters at
// the lines' ends with their leaders, and the highlighted station's line.
// Where the letters stand is tests/app/test_chart_letters.cpp's.

#include <QByteArray>
#include <QColor>
#include <QList>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <chrono>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "../app/chart_test_support.hpp"
#include "chart_view_rig.hpp"
#include "mov/app/chart_color.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/core/sample.hpp"
#include "mov/test/design.hpp"
#include "mov/test/must.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/letter_column.hpp"

namespace {

namespace app = mov::app;
namespace chart = mov::test::chart;
namespace core = mov::core;
using Catch::Matchers::WithinAbs;
using mov::test::chart_view::ChartViewRig;
using namespace std::chrono_literals;

/// The letter that a line's end is marked with.
[[nodiscard]] QString letter_of(const QQuickItem& mark) {
  return mark.property("seriesColor").value<app::ChartColor>().letter();
}

/// The panel's chart in Compare mode: the letters at the lines' ends.
const QByteArray compare_card = R"(
import QtQuick
import MetOceanViewer
import MetOceanViewer.Design
Rectangle {
    id: card
    required property Chart chart
    width: 472
    height: 440
    color: Tokens.surfaceSolid
    ChartView {
        objectName: "chartView"
        width: parent.width
        chart: card.chart
        surface: card.chart.panel
        lettersAtEnds: true
        Accessible.name: "Water level chart, 3 stations"
    }
}
)";

/// `stations` gauges, A and on, all with one level, so that their lines end at
/// one place.
[[nodiscard]] app::ChartContent gauges(std::size_t stations) {
  std::vector<app::ChartSeries> series;
  for (std::size_t slot = 0; slot < stations; ++slot) {
    auto one = chart::chart_series(
        chart::gauge_specs()[0],
        chart::station(std::string{"872984"} + std::to_string(slot)));
    one.color = mov::test::must(mov::view::CompareSlot::make(slot));
    series.push_back(std::move(one));
  }
  return chart::content_of(std::move(series));
}

[[nodiscard]] ChartViewRig compare_rig(std::size_t stations) {
  return ChartViewRig{
      gauges(stations),
      chart::t0 + 73h,
      {.source = compare_card, .view = "chartView", .expanded = false}};
}

/// The stroke's width of a line of LineLayer.
[[nodiscard]] double stroke_of(const QQuickItem& line) {
  const auto children = line.findChildren<QObject*>();
  const auto path = std::ranges::find_if(children, [](const QObject* child) {
    return child->inherits("QQuickShapePath");
  });
  REQUIRE(path != children.end());
  return (*path)->property("strokeWidth").toDouble();
}

}  // namespace

TEST_CASE("Compared lines end at their letters, in a column of its own",
          "[ui][chart_view][chart_compare]") {
  ChartViewRig rig = compare_rig(3);
  const QRectF plot = rig.plot(0);
  CHECK_THAT(rig.view().width() - plot.right(),
             WithinAbs(mov::view::letter_column_px, 0.01));
  const QList<QQuickItem*> letters = rig.all("endLetter");
  REQUIRE(letters.size() == 3);
  std::vector<double> centres;
  for (const QQuickItem* const letter : letters) {
    const QRectF disc = rig.place(*letter);
    CHECK_THAT(disc.width(), WithinAbs(mov::view::letter_disc_px, 0.01));
    CHECK(disc.left() > plot.right());
    CHECK(disc.right() <= rig.view().width() + 0.01);
    centres.push_back(disc.center().y() - plot.top());
  }
  const auto* const model = rig.surface().letters();
  for (int row = 0; row < 3; ++row) {
    CHECK_THAT(
        centres.at(static_cast<std::size_t>(row)),
        WithinAbs(
            model->data(model->index(row), app::LetterListModel::DiscYRole)
                .toDouble(),
            0.01));
  }
  // The three lines end at one place.
  CHECK(centres[1] - centres[0] >= mov::view::letter_spacing_px - 0.01);

  // In the slot's color, the letter on it.
  CHECK(letter_of(*letters[1]) == "B");
  CHECK(letters[1]->property("ink").value<QColor>() ==
        mov::test::design_tokens(rig.harness())
            .property("compareSlots")
            .value<QList<QColor>>()
            .at(1));
}

TEST_CASE("A leader joins a line's end to its letter",
          "[ui][chart_view][chart_compare]") {
  ChartViewRig rig = compare_rig(3);
  const QRectF plot = rig.plot(0);
  const QList<QQuickItem*> leaders = rig.all("letterLeader");
  const QList<QQuickItem*> letters = rig.all("endLetter");
  REQUIRE(leaders.size() == 3);
  const auto* const model = rig.surface().letters();
  for (int row = 0; row < 3; ++row) {
    const auto cell = [&](int role) {
      return model->data(model->index(row), role).toDouble();
    };
    const QQuickItem& leader = *leaders[row];
    const double middle = leader.height() / 2;
    const QPointF from = leader.mapToItem(&rig.view(), QPointF{0, middle});
    const QPointF to =
        leader.mapToItem(&rig.view(), QPointF{leader.width(), middle});
    CHECK_THAT(from.x() - plot.left(),
               WithinAbs(cell(app::LetterListModel::LeaderXRole), 0.01));
    CHECK_THAT(from.y() - plot.top(),
               WithinAbs(cell(app::LetterListModel::LeaderYRole), 0.01));
    const QRectF disc = rig.place(*letters[row]);
    CHECK_THAT(to.x(), WithinAbs(disc.left(), 0.01));
    CHECK_THAT(to.y(), WithinAbs(disc.center().y(), 0.01));
  }
}

TEST_CASE("A hidden station has no letter, and each pane its own",
          "[ui][chart_view][chart_compare]") {
  ChartViewRig rig = compare_rig(3);
  rig.chart().setVisible(1, false);
  rig.settle();
  const QList<QQuickItem*> letters = rig.all("endLetter");
  REQUIRE(letters.size() == 2);
  CHECK(letter_of(*letters[1]) == "C");

  // The second station shows the difference: another pane.
  std::vector<app::ChartSeries> series;
  for (std::size_t i = 0; i < 2; ++i) {
    auto one = chart::chart_series(chart::gauge_specs()[i * 2],
                                   chart::station("8729840"));
    one.color = mov::test::must(mov::view::CompareSlot::make(i));
    one.starts_visible = true;
    series.push_back(std::move(one));
  }
  rig.chart().set_content(chart::content_of(std::move(series)), app::Reset{});
  rig.settle();
  for (const auto& [row, letter] : {std::pair{0, "A"}, std::pair{1, "B"}}) {
    const QList<QQuickItem*> own =
        ChartViewRig::all(rig.pane(row), "endLetter");
    REQUIRE(own.size() == 1);
    CHECK(letter_of(*own[0]) == letter);
  }
}

TEST_CASE("A station's own chart keeps no room for letters",
          "[ui][chart_view][chart_compare]") {
  ChartViewRig rig{gauges(2)};
  CHECK_THAT(rig.plot(0).right(), WithinAbs(rig.view().width(), 0.01));
  CHECK(rig.all("endLetter").isEmpty());
}

TEST_CASE("The highlighted station's line is wider, and over the others",
          "[ui][chart_view][chart_compare]") {
  ChartViewRig rig = compare_rig(3);
  const auto lines = [&rig] { return rig.all("series"); };
  REQUIRE(lines().size() == 3);
  for (const QQuickItem* const line : lines()) {
    CHECK(stroke_of(*line) == 2.0);
    CHECK(line->parentItem()->z() == 0);
  }
  rig.chart().set_highlighted(mov::view::CompareSlot::make(1));
  CHECK(stroke_of(*lines()[0]) == 2.0);
  CHECK(stroke_of(*lines()[1]) == 3.5);
  CHECK(lines()[1]->parentItem()->z() > lines()[2]->parentItem()->z());
  rig.set_token("highContrast", true);
  CHECK(stroke_of(*lines()[1]) == 5.0);
}
