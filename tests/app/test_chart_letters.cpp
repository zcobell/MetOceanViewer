// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The letters at the ends of a compare chart's lines
// (mov/app/chart_letters.hpp; docs/chart-design.md §7.3): where a line ends,
// who has a letter, and the leader; and the surface's model of them.

#include <QPointF>
#include <QString>
#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "chart_test_support.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_color.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_letters.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/sample.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/letter_column.hpp"

namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using app::LineLetter;
using Catch::Approx;
using mov::test::must;
using namespace mov::test::chart;

namespace {

/// Hourly values, one station's each, of slot A and on, over ten hours.
[[nodiscard]] app::ChartContent stations(
    const std::vector<std::vector<double>>& levels) {
  std::vector<app::ChartSeries> series;
  for (std::size_t i = 0; i < levels.size(); ++i) {
    series.push_back(chart_series({.step = 1h,
                                   .count = levels[i].size(),
                                   .sample = values(levels[i]),
                                   .datum = core::VerticalDatum::mllw},
                                  station(std::to_string(8'000'000 + i))));
    series.back().color = must(view::CompareSlot::make(i));
  }
  return content_of(std::move(series), range(t0, t0 + 10h));
}

/// `content`, able to zoom in on less than ten hours: beside its lines a gauge
/// of 6-minute values, which is hidden.
[[nodiscard]] Scene zoomable(const app::ChartContent& content) {
  std::vector<app::ChartSeries> all{content.series().begin(),
                                    content.series().end()};
  all.push_back(chart_series({.count = 101}, station("8729840")));
  Scene scene{content_of(std::move(all))};
  scene.visible.back() = false;
  return scene;
}

/// Where the disc of a line that ends at `value` stands, with no other near:
/// at its height, wholly inside the pane.
[[nodiscard]] Approx disc_at(const app::PaneDrawing& pane, double value) {
  return Approx(std::clamp(pane.y_of(value), 7.5, pane.height_px - 7.5));
}

[[nodiscard]] QString letters_of(const std::vector<LineLetter>& letters) {
  QString out;
  for (const LineLetter& l : letters) {
    out += l.color.letter();
  }
  return out;
}

/// Ten hours at one level: a line to the span's end.
[[nodiscard]] std::vector<double> flat(double level, std::size_t count = 11) {
  return std::vector(count, level);
}

}  // namespace

TEST_CASE("a letter stands at its line's end, joined to it",
          "[app][chart][chart_letters]") {
  const Scene scene{stations({flat(0.2), flat(0.8)})};
  const app::Drawing drawing = scene.draw();
  const auto letters = app::line_letters(drawing);
  REQUIRE(letters_of(letters) == QStringLiteral("AB"));
  const app::PaneDrawing& pane = drawing.panes.at(0);
  for (std::size_t i = 0; i < 2; ++i) {
    const LineLetter& l = letters[i];
    CHECK(l.series == i);
    CHECK(l.pane == 0);
    CHECK(std::cmp_equal(l.color.index(), i));
    CHECK(l.y == disc_at(pane, i == 0 ? 0.2 : 0.8));
    const QPointF end = must(l.leader_from);
    CHECK(end.x() == Approx(440.0).margin(0.01));
    CHECK(end.y() == Approx(pane.y_of(i == 0 ? 0.2 : 0.8)));
  }
}

TEST_CASE("a line that ends early has its disc and no leader",
          "[app][chart][chart_letters]") {
  // 44 px an hour: A ends at hour 4, B with the window, C at hour 9.
  auto content = stations({flat(0.2, 5), flat(0.8), flat(0.5, 10)});
  Scene scene{std::move(content)};
  const auto letters = app::line_letters(scene.draw());
  REQUIRE(letters_of(letters) == QStringLiteral("ABC"));
  CHECK_FALSE(letters[0].leader_from);
  CHECK(letters[0].y == disc_at(scene.draw().panes.at(0), 0.2));
  CHECK(letters[1].leader_from);
  CHECK_FALSE(letters[2].leader_from);  // 44 px
  // 20 px an hour.
  scene.size.width_px = 200.0;
  CHECK(must(app::line_letters(scene.draw())[2].leader_from).x() ==
        Approx(180.0));
}

TEST_CASE("a line that runs on past the window ends where it leaves it",
          "[app][chart][chart_letters]") {
  // From 0 up to 1 m in ten hours.
  std::vector<double> rising;
  for (int i = 0; i <= 10; ++i) {
    rising.push_back(0.1 * i);
  }
  Scene scene = zoomable(stations({rising}));

  // The window ends midway between two values.
  scene.show(range(t0 + 2h, t0 + 5h + 30min));
  const app::Drawing drawing = scene.draw();
  const auto letters = app::line_letters(drawing);
  REQUIRE(letters.size() == 1);
  const QPointF end = must(letters[0].leader_from);
  CHECK(end.x() == Approx(440.0));
  // The pane is scaled to the values in the window, up to 0.5: the line has
  // left it by a little, and the leader begins at the edge.
  const double crossing = drawing.panes.at(0).y_of(0.55);
  CHECK(crossing < 0.0);
  CHECK(crossing > -view::letter_disc_px);
  CHECK(end.y() == 0.0);
  // Also with no value in the window: the line is seen, so it has its letter.
  scene.show(range(t0 + 2h + 6min, t0 + 2h + 54min));
  CHECK(letters_of(app::line_letters(scene.draw())) == QStringLiteral("A"));
}

TEST_CASE("a spike just past the window has no leader through the panes above",
          "[app][chart][chart_letters]") {
  // The window ends between 0.2 m and the 5 m of the next hour.
  Scene scene = zoomable(stations({{0.1, 0.2, 0.1, 0.2, 0.1, 0.2, 5.0, 0.2}}));
  scene.show(range(t0 + 1h, t0 + 5h + 30min));
  const app::Drawing drawing = scene.draw();
  REQUIRE(drawing.panes.at(0).y_of(2.6) < -view::letter_disc_px);
  const auto letters = app::line_letters(drawing);
  REQUIRE(letters.size() == 1);
  CHECK(letters[0].y == Approx(7.5));
  CHECK_FALSE(letters[0].leader_from);
}

TEST_CASE("a line far outside its pane has its disc at the edge, no leader",
          "[app][chart][chart_letters]") {
  // B's two values, ten hours apart, are both out of the window, whose pane is
  // scaled to A's: B crosses it far above.
  std::vector<double> a;
  for (int i = 0; i <= 10; ++i) {
    a.push_back(i % 2 == 0 ? 0.1 : 0.2);
  }
  auto content = stations({a});
  std::vector<app::ChartSeries> both{content.series().begin(),
                                     content.series().end()};
  both.push_back(chart_series({.step = 10h,
                               .count = 2,
                               .sample = values({40.0, 60.0}),
                               .datum = core::VerticalDatum::mllw},
                              station("8000001")));
  both.back().color = must(view::CompareSlot::make(1));
  Scene scene = zoomable(content_of(std::move(both)));
  scene.show(range(t0 + 2h, t0 + 8h));
  const app::Drawing drawing = scene.draw();
  const auto letters = app::line_letters(drawing);
  REQUIRE(letters_of(letters) == QStringLiteral("AB"));
  CHECK(letters[0].leader_from);
  CHECK(letters[1].y == Approx(7.5));
  CHECK_FALSE(letters[1].leader_from);
}

TEST_CASE("a lone value at the end is the line's end",
          "[app][chart][chart_letters]") {
  std::vector<double> broken = flat(0.2);
  std::fill(broken.begin() + 5, broken.end() - 1, missing);
  broken.back() = 0.7;
  const Scene scene{stations({broken})};
  const app::Drawing drawing = scene.draw();
  const auto letters = app::line_letters(drawing);
  REQUIRE(letters.size() == 1);
  CHECK(letters[0].y == disc_at(drawing.panes.at(0), 0.7));
}

TEST_CASE("nothing seen in the window, no letter",
          "[app][chart][chart_letters]") {
  // B ends at hour 3 and C is out; D is hidden.
  Scene scene = zoomable(
      stations({flat(0.2), flat(0.4, 4), std::vector(11, missing), flat(0.6)}));
  scene.visible[3] = false;
  CHECK(letters_of(app::line_letters(scene.draw())) == QStringLiteral("AB"));
  scene.show(range(t0 + 5h, t0 + 8h));
  CHECK(letters_of(app::line_letters(scene.draw())) == QStringLiteral("A"));
}

TEST_CASE("letters of lines that end together stand apart, in slot order",
          "[app][chart][chart_letters]") {
  const Scene scene{stations({flat(0.5), flat(0.5), flat(0.5)})};
  const app::Drawing drawing = scene.draw();
  const auto letters = app::line_letters(drawing);
  REQUIRE(letters.size() == 3);
  const double middle = drawing.panes.at(0).y_of(0.5);
  CHECK(letters[0].y == Approx(middle - 17.0));
  CHECK(letters[1].y == Approx(middle));
  CHECK(letters[2].y == Approx(middle + 17.0));
  // Each leader begins at the line.
  CHECK(must(letters[0].leader_from).y() == Approx(middle));
}

TEST_CASE("each pane has its own letters", "[app][chart][chart_letters]") {
  Scene scene{stations({flat(0.5), flat(0.5)})};
  scene.layout = app::PaneLayout::stacked;
  const app::Drawing drawing = scene.draw();
  const auto letters = app::line_letters(drawing);
  REQUIRE(letters.size() == 2);
  CHECK(letters[0].pane == 0);
  CHECK(letters[1].pane == 1);
  CHECK(letters[1].y == Approx(drawing.panes.at(1).y_of(0.5)));
}

TEST_CASE("the letters are in the order of the series, not of the panes",
          "[app][chart][chart_letters]") {
  // A and C share the pane above B's.
  const auto level = [](const std::string& id) {
    return chart_series({.datum = core::VerticalDatum::mllw}, station(id));
  };
  std::vector<app::ChartSeries> series{
      level("8000000"),
      chart_series({.quantity = core::Quantity::water_temperature,
                    .unit = core::TemperatureUnit::celsius},
                   station("8000001")),
      level("8000002")};
  for (std::size_t i = 0; i < series.size(); ++i) {
    series[i].color = must(view::CompareSlot::make(i));
  }
  const Scene scene{content_of(std::move(series))};
  const auto letters = app::line_letters(scene.draw());
  CHECK(letters_of(letters) == QStringLiteral("ABC"));
  REQUIRE(letters.size() == 3);
  CHECK(letters[1].pane == 1);
  CHECK(letters[2].pane == 0);
}

TEST_CASE("a pane too short for its letters, or without a size, has none",
          "[app][chart][chart_letters]") {
  Scene scene{stations({flat(0.5), flat(0.5)})};
  // Two do not fit in 20 px; one does.
  scene.layout = app::PaneLayout::overlay;
  scene.size.pane_heights_px = {20.0};
  CHECK(app::line_letters(scene.draw()).empty());
  scene.visible[1] = false;
  CHECK(app::line_letters(scene.draw()).size() == 1);
  // Not laid out yet.
  scene.size.pane_heights_px = {};
  CHECK(app::line_letters(scene.draw()).empty());
  scene.size = panel_size();
  scene.size.width_px = 0.0;
  CHECK(app::line_letters(scene.draw()).empty());
}

TEST_CASE("a surface lists the letters, and none for a station's own chart",
          "[app][chart][chart_letters]") {
  mov::test::ManualTime time{t0 + 9000h};
  app::Chart chart{time, time};
  app::ChartSurface& surface = *chart.expanded();
  surface.setGeometry(panel_geometry());
  surface.setActive(true);
  chart.set_content(content_from(gauge_specs()), app::Reset{});
  time.advance(0ms);
  const app::LetterListModel& model = *surface.letters();
  CHECK(model.rowCount({}) == 0);

  const ModelMirror mirror{model};
  chart.set_content(stations({flat(0.2, 5), flat(0.8)}), app::Reset{});
  time.advance(0ms);
  REQUIRE(model.rowCount({}) == 2);
  const auto cell = [&](int row, int role) {
    return model.data(model.index(row), role);
  };
  using enum app::LetterListModel::Role;
  CHECK(cell(1, ColorRole).value<app::ChartColor>() ==
        must(view::CompareSlot::make(1)));
  CHECK(cell(1, PaneRole) == 0);
  CHECK(cell(1, LeaderShownRole) == true);
  CHECK(cell(1, LeaderXRole).toDouble() == Approx(440.0).margin(0.01));
  const app::PaneDrawing pane = must(surface.drawing()).panes.at(0);
  CHECK(cell(1, LeaderYRole).toDouble() == Approx(pane.y_of(0.8)));
  CHECK(cell(1, DiscYRole).toDouble() == disc_at(pane, 0.8));
  CHECK(cell(0, LeaderShownRole) == false);

  surface.setStacked(true);
  time.advance(0ms);
  CHECK(cell(1, PaneRole) == 1);
  chart.setVisible(0, false);
  time.advance(0ms);
  CHECK(model.rowCount({}) == 1);
  CHECK(mirror.matches());
  CHECK(mirror.removed == 1);
}
