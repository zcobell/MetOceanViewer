// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// make_drawing and make_overview (mov/app/chart_drawing.hpp;
// docs/chart-design.md §5.6, §6.1, §7.1): the panes, the lines and the ticks
// of a chart over one window, as functions over values.

#include <QList>
#include <QLocale>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "chart_test_support.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/test/must.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/value_axis.hpp"

namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using Catch::Approx;
using namespace mov::test::chart;
using Indices = std::vector<std::size_t>;

namespace {

const QString nothing_yet = QStringLiteral("No observations yet");
const QString none_in_range = QStringLiteral("No values in this range");
const QString none_here = QStringLiteral("No values here");

[[nodiscard]] double x_ms(core::Time t) {
  return static_cast<double>(t.time_since_epoch().count());
}

[[nodiscard]] QStringList titles(const app::Drawing& drawing) {
  QStringList out;
  for (const app::PaneDrawing& pane : drawing.panes) {
    out << pane.title;
  }
  return out;
}

[[nodiscard]] SeriesSpec other(core::Quantity quantity, core::Unit unit) {
  return {.role = view::SeriesRole::other,
          .quantity = quantity,
          .unit = std::move(unit)};
}

[[nodiscard]] app::Overview overview_of(const app::ChartContent& content,
                                        const std::vector<bool>& visible,
                                        double width_px = 400.0) {
  return app::make_overview(
      content, visible,
      {.width_px = width_px,
       .device_pixel_ratio = 1.0,
       .time_labels = {.time_px = 60.0, .day_px = 60.0, .month_px = 60.0},
       .line_widths = {}},
      QLocale::c());
}

}  // namespace

// ---- Panes ----

TEST_CASE("a pane per axis, of the shown series",
          "[app][chart][chart_drawing]") {
  Scene scene{content_from(gauge_specs())};
  const auto two = scene.draw();
  REQUIRE(two.panes.size() == 1);  // the residual starts hidden
  CHECK(two.panes[0].title == QStringLiteral("Water level"));
  CHECK(two.panes[0].unit == QStringLiteral("m above MLLW"));
  CHECK(two.panes[0].series == Indices{0, 1});
  CHECK(two.series[2].lines.isEmpty());

  scene.visible = {false, true, true};
  const auto drawing = scene.draw();
  // A prediction alone is still a water level.
  CHECK(titles(drawing) ==
        QStringList{QStringLiteral("Water level"), QStringLiteral("Residual")});
  CHECK(drawing.panes[0].series == Indices{1});
  CHECK(drawing.panes[1].unit == QStringLiteral("m"));
  CHECK(drawing.series[0].lines.isEmpty());
  CHECK(drawing.series[1].lines.size() == 1);
  // A pane keeps its identity when its first series is hidden.
  CHECK(drawing.panes[0].key == two.panes[0].key);
}

TEST_CASE("the panes there is no room for are named, not drawn",
          "[app][chart][chart_drawing]") {
  using core::Quantity;
  Scene scene{content_from(
      {other(Quantity::water_level, core::LengthUnit::meter),
       other(Quantity::air_temperature, core::TemperatureUnit::celsius),
       other(Quantity::wind_direction, core::degree())})};
  scene.max_panes = 2;
  const auto drawing = scene.draw();
  CHECK(drawing.panes.size() == 2);
  CHECK(drawing.omitted_panes ==
        QStringList{QStringLiteral("Wind direction (from)")});
  CHECK(drawing.series[2].lines.isEmpty());
}

TEST_CASE("stacked, each station has its own pane",
          "[app][chart][chart_drawing]") {
  Scene scene{content_of({chart_series(gauge_specs()[0], station("8729840")),
                          chart_series(gauge_specs()[0], station("8735180"))})};
  CHECK(scene.draw().panes.size() == 1);
  scene.layout = app::PaneLayout::stacked;
  const auto stacked = scene.draw();
  REQUIRE(stacked.panes.size() == 2);
  CHECK(stacked.panes[1].series == Indices{1});
}

TEST_CASE("a compared station's own pane is titled by it",
          "[app][chart][chart_drawing]") {
  using core::Quantity;
  const auto member = [](std::size_t slot, const SeriesSpec& spec) {
    auto out = chart_series(spec, station(std::to_string(8729840 + slot)));
    const auto color = mov::test::must(view::CompareSlot::make(slot));
    out.color = color;
    out.label = QStringLiteral("Gauge ") + app::letter_of(color);
    return out;
  };
  const SeriesSpec level = gauge_specs()[gauge::observed];
  Scene scene{content_of({member(0, level), member(1, level)})};
  // One pane for both: its quantity.
  CHECK(titles(scene.draw()) == QStringList{QStringLiteral("Water level")});

  scene.layout = app::PaneLayout::stacked;
  CHECK(titles(scene.draw()) == QStringList{QStringLiteral("A · Gauge A"),
                                            QStringLiteral("B · Gauge B")});
  CHECK(scene.draw().panes[0].unit == QStringLiteral("m above MLLW"));
  scene.max_panes = 1;
  CHECK(scene.draw().omitted_panes ==
        QStringList{QStringLiteral("B · Gauge B")});

  // Of two quantities each pane says which is its, hidden or not.
  Scene mixed{content_of(
      {member(0, level), member(1, other(Quantity::air_temperature,
                                         core::TemperatureUnit::celsius))})};
  mixed.layout = app::PaneLayout::stacked;
  const QStringList both{QStringLiteral("A · Water level · Gauge A"),
                         QStringLiteral("B · Air temperature · Gauge B")};
  CHECK(titles(mixed.draw()) == both);
  mixed.visible = {false, true};
  CHECK(titles(mixed.draw()) == both.sliced(1));
}

TEST_CASE("every series hidden leaves the time axis",
          "[app][chart][chart_drawing]") {
  Scene scene{content_from(gauge_specs())};
  scene.visible = {false, false, false};
  const auto drawing = scene.draw();
  CHECK(drawing.panes.empty());
  CHECK_FALSE(drawing.ticks.empty());
}

TEST_CASE("panes come before their size, lines and ticks after it",
          "[app][chart][chart_drawing]") {
  // QML needs the panes to lay out the plot whose size it then gives.
  Scene scene{content_from(gauge_specs())};
  scene.size.width_px = 0.0;
  scene.size.pane_heights_px = {};
  const auto drawing = scene.draw();
  REQUIRE(drawing.panes.size() == 1);
  CHECK(drawing.panes[0].ticks.empty());
  CHECK(drawing.series[0].lines.isEmpty());
  CHECK(drawing.ticks.empty());
}

// ---- The value axis ----

TEST_CASE("a higher value is higher up", "[app][chart][chart_drawing]") {
  const auto drawing = Scene{content_from(gauge_specs())}.draw();
  const app::PaneDrawing& pane = drawing.panes.at(0);
  REQUIRE(pane.ticks.size() >= 2);
  CHECK(std::ranges::is_sorted(pane.ticks, std::greater{},
                               &app::ValueTickMark::y));
  for (const app::ValueTickMark& tick : pane.ticks) {
    // The label's own value stands at the tick: one formula for both.
    CHECK(tick.y == Approx(pane.y_of(tick.text.toDouble())));
  }
  CHECK(pane.y_of(pane.range.max()) == Approx(0.0).margin(1e-9));
  CHECK(pane.y_of(pane.range.min()) == Approx(pane.height_px));
}

TEST_CASE("the zero of a pane of differences is marked",
          "[app][chart][chart_drawing]") {
  auto specs = gauge_specs();
  for (auto& spec : specs) {
    spec.count = 3;
    spec.sample = values({-0.2, 0.1, 0.2});
  }
  Scene scene{content_from(specs)};
  scene.visible = {true, true, true};
  const auto zeros = [drawing = scene.draw()](std::size_t pane) {
    return std::ranges::count(drawing.panes.at(pane).ticks, true,
                              &app::ValueTickMark::zero_line);
  };
  CHECK(zeros(0) == 0);  // a level's zero is its datum, a line like any
  CHECK(zeros(1) == 1);
}

TEST_CASE("an empty pane keeps the range of the drawing before",
          "[app][chart][chart_drawing]") {
  // Observed for an hour, then nothing to the end of the day.
  Scene scene{content_from(
      {{.count = 11, .sample = values({5, 6, 7, 8, 9, 10, 9, 8, 7, 6, 5})}},
      range(t0, t0 + 24h))};
  const auto before = scene.draw();
  CHECK(before.panes[0].range.max() == Approx(10.25));
  scene.show(range(t0 + 12h, t0 + 24h));
  CHECK(scene.draw(&before).panes[0].range == before.panes[0].range);
  // Without one: [0, 1].
  CHECK(scene.draw().panes[0].range == view::PlotRange::initial());
}

TEST_CASE("the first pane keeps its top free, and no other",
          "[app][chart][chart_drawing]") {
  Scene scene{content_from(gauge_specs())};
  scene.visible = {true, true, true};
  scene.size.free_top_px = 34.0;
  const auto drawing = scene.draw();
  const auto top_of = [&drawing](std::size_t pane) {
    const app::PaneDrawing& p = drawing.panes.at(pane);
    return p.y_of(p.fitted.max());
  };
  CHECK(top_of(0) == Approx(34.0));
  CHECK(top_of(1) == Approx(0.0).margin(1e-9));
}

// ---- Nothing observed yet ----

TEST_CASE("a pane says why nothing is drawn in it",
          "[app][chart][chart_drawing]") {
  const core::Time now = t0 + 24h;
  const auto empty_texts = [now](const std::vector<SeriesSpec>& specs,
                                 core::TimeRange window,
                                 std::vector<bool> visible) {
    Scene scene{content_from(specs, range(t0, t0 + 96h))};
    scene.now = now;
    scene.visible = std::move(visible);
    scene.show(window);
    QStringList out;
    for (const app::PaneDrawing& pane : scene.draw().panes) {
      out << pane.empty_text;
    }
    return out;
  };
  // As CO-OPS sends a range past now: observations so far and no row after
  // them, the prediction to the end; the residual where both are.
  auto specs = gauge_specs();
  specs[0].count = specs[2].count = 241;  // to t0 + 24 h, now
  specs[1].count = 961;
  const auto future = range(t0 + 48h, t0 + 72h);
  const auto across_now = range(t0 + 12h, t0 + 36h);

  SECTION("wholly after now") {
    // The first pane has the prediction.
    CHECK(empty_texts(specs, future, {true, true, true}) ==
          QStringList{QString{}, nothing_yet});
    CHECK(empty_texts(specs, future, {true, false, false}) ==
          QStringList{nothing_yet});
  }
  SECTION("a gauge that is out up to now is out, not yet to come") {
    specs[0].sample = specs[2].sample = all_missing();
    CHECK(empty_texts(specs, across_now, {true, false, true}) ==
          QStringList{none_here, none_here});
    // The whole span, which ends 1 ms after its last sample.
    CHECK(empty_texts(specs, range(t0, t0 + 96h + 1ms), {true, true, true}) ==
          QStringList{QString{}, none_in_range});
  }
  SECTION("a prediction is not an observation") {
    specs[1].sample = all_missing();
    CHECK(empty_texts(specs, future, {false, true, false}) ==
          QStringList{none_here});
  }
  SECTION("in the past nothing is still to come") {
    specs[0].sample = all_missing();
    CHECK(empty_texts(specs, range(t0, t0 + 12h), {true, false, false}) ==
          QStringList{none_here});
  }
  SECTION("zoomed into an outage") {
    specs[0].sample = [](std::size_t i) {
      return core::finite_or_missing(i >= 50 and i < 150 ? missing : 1.0);
    };
    CHECK(empty_texts(specs, range(t0 + 6h, t0 + 14h), {true, false, false}) ==
          QStringList{none_here});
    CHECK(empty_texts(specs, range(t0 + 6h, t0 + 16h), {true, false, false}) ==
          QStringList{QString{}});
  }
  SECTION("a line between two samples is something to see") {
    // Every six hours, beside the prediction's six minutes, which allow a
    // window of an hour.
    specs[0].step = 6h;
    specs[0].count = 5;
    const auto between = range(t0 + 7h, t0 + 8h);
    CHECK(empty_texts(specs, between, {true, false, false}) ==
          QStringList{QString{}});
    specs[0].sample = values({1.0, missing, missing, 1.0, 1.0});
    CHECK(empty_texts(specs, between, {true, false, false}) ==
          QStringList{none_here});
  }
}

// ---- Lines ----

TEST_CASE("a line runs on to the sample past the window",
          "[app][chart][chart_drawing]") {
  Scene scene{content_from({{.step = 1h, .count = 73}})};
  scene.show(range(t0 + 10h + 30min, t0 + 30h + 30min));
  const auto drawing = scene.draw();
  REQUIRE(drawing.series[0].lines.size() == 1);
  const auto& line = drawing.series[0].lines.front();
  CHECK(line.front().x() == x_ms(t0 + 10h));
  CHECK(line.back().x() == x_ms(t0 + 31h));
  // On the plot a point stands where its time and its value do.
  const app::PaneDrawing& pane = drawing.panes.front();
  const QPointF at = drawing.place(pane, line[1]);
  CHECK(line[1].x() == x_ms(t0 + 11h));
  CHECK(at.x() == drawing.x_of(t0 + 11h));
  CHECK(at.y() == pane.y_of(line[1].y()));
}

TEST_CASE("each series' lines say whose they are",
          "[app][chart][chart_drawing]") {
  const app::ChartContent content =
      content_from({{.role = view::SeriesRole::predicted,
                     .quantity = core::Quantity::water_level_prediction},
                    {.role = view::SeriesRole::observed}});
  const auto drawing = Scene{content}.draw();
  const app::Overview overview = overview_of(content, {true, true}, 440.0);
  REQUIRE(drawing.series.size() == 2);
  REQUIRE(overview.series.size() == 2);
  for (std::size_t i = 0; i < 2; ++i) {
    const app::PaneSeries whose = app::pane_series(content.series()[i], i);
    CHECK(std::cmp_equal(whose.index, i));
    CHECK(whose.pattern == (i == 0 ? view::LinePattern::short_dashes
                                   : view::LinePattern::solid));
    CHECK(whose.observed == (i == 1));
    CHECK(drawing.series[i].series == whose);
    CHECK(overview.series[i].series == whose);
  }
}

TEST_CASE("a predicted line is dashed while its dashes can be seen",
          "[app][chart][chart_drawing]") {
  SeriesSpec observed = hourly_tide(60);
  observed.role = view::SeriesRole::observed;
  observed.quantity = core::Quantity::water_level;
  Scene scene{content_from({hourly_tide(60), observed})};
  const auto dashed = [&scene] {
    const auto drawing = scene.draw();
    // The swatches' pattern is the series' own, at every zoom.
    CHECK(drawing.series[0].series.pattern == view::LinePattern::short_dashes);
    CHECK(drawing.series[1].pattern == view::LinePattern::solid);
    return drawing.series[0].pattern == view::LinePattern::short_dashes;
  };
  CHECK_FALSE(dashed());
  scene.show(range(t0 + 240h, t0 + 240h + 374h));
  CHECK_FALSE(dashed());
  scene.show(range(t0 + 240h, t0 + 240h + 354h));
  CHECK(dashed());
  // Two minutes from the limit, a rule that asked what the window shows would
  // change its mind in a pan.
  const auto limit = std::chrono::floor<std::chrono::minutes>(
      mov::test::must(scene.content.series()[0].series->swing()) *
      (scene.size.width_px /
       (view::min_dashed_swing_widths * scene.size.line_widths.other)));
  for (const bool below : {true, false}) {
    scene.show(range(t0 + 240h, t0 + 240h + limit + (below ? -2min : 2min)));
    for (int pan = 0; pan < 100; ++pan) {
      scene.viewport = scene.viewport.panned(pan % 2 == 0 ? 7h : 11min);
      REQUIRE(dashed() == below);
    }
  }
  // As wide as three panels, the longer window has room for them.
  scene.show(range(t0 + 240h, t0 + 240h + 374h));
  scene.size.width_px = 1320.0;
  CHECK(dashed());

  const app::Overview overview =
      overview_of(scene.content, {true, true}, 440.0);
  CHECK(overview.series[0].pattern == view::LinePattern::solid);
  CHECK(overview_of(scene.content, {true, true}, 4400.0).series[0].pattern ==
        view::LinePattern::short_dashes);
}

TEST_CASE("a layer's lines are in its style while that can be seen",
          "[app][chart][chart_drawing]") {
  SeriesSpec observed = hourly_tide(60);
  observed.role = view::SeriesRole::observed;
  observed.quantity = core::Quantity::water_level;
  const app::ChartContent solid = content_from({observed, hourly_tide(60)});
  const auto style =
      GENERATE(view::LineStyle::solid, view::LineStyle::long_dashes,
               view::LineStyle::dotted);
  const view::LinePattern own = view::pattern_of(style);
  CAPTURE(own);
  Scene scene{solid.with_line(style)};
  scene.show(range(t0 + 240h, t0 + 240h + 72h));
  const auto near = scene.draw();
  CHECK(near.series[0].pattern == own);
  // A prediction among them keeps the dash that says so.
  CHECK(near.series[1].pattern == view::LinePattern::short_dashes);
  // The overview, of all sixty days, is too dense; in a wide one it is not.
  const app::Overview overview =
      overview_of(scene.content, {true, true}, 440.0);
  CHECK(overview.series[0].pattern == view::LinePattern::solid);
  CHECK(overview.series[0].series.pattern == own);
  CHECK(overview_of(scene.content, {true, true}, 4400.0).series[0].pattern ==
        own);
  // It is the same chart: no visibility and no pane goes with the style.
  CHECK(app::same_series(solid.series()[0], scene.content.series()[0]));
}

TEST_CASE("long dashes give way to a solid line before short ones do",
          "[app][chart][chart_drawing]") {
  SeriesSpec observed = hourly_tide(60);
  observed.role = view::SeriesRole::observed;
  observed.quantity = core::Quantity::water_level;
  Scene scene{content_from({observed, hourly_tide(60)})
                  .with_line(view::LineStyle::long_dashes)};
  // 364 hours is the short dashes' limit in 440 px, for a line of 1.5 px. The
  // run's water level is drawn 2 px wide, and 147 hours the limit of its long
  // ones: at 196 of 1.5 px, it repeats every 26 px.
  scene.show(range(t0 + 240h, t0 + 240h + 150h));
  const auto drawing = scene.draw();
  CHECK(drawing.series[0].pattern == view::LinePattern::solid);
  CHECK_FALSE(drawing.series[0].dense);
  CHECK(drawing.series[1].pattern == view::LinePattern::short_dashes);
  scene.show(range(t0 + 240h, t0 + 240h + 144h));
  CHECK(scene.draw().series[0].pattern == view::LinePattern::long_dashes);
}

TEST_CASE("one sample is a marker, and none is nothing",
          "[app][chart][chart_drawing]") {
  const auto one =
      Scene{content_from({{.count = 1, .sample = values({2.5})}})}.draw();
  CHECK(one.series[0].lines.isEmpty());
  REQUIRE(one.series[0].markers.size() == 1);
  CHECK(one.series[0].markers.front() == QPointF{x_ms(t0), 2.5});

  const auto out =
      Scene{content_from({{.count = 5, .sample = all_missing()}})}.draw();
  CHECK(out.panes.size() == 1);
  CHECK(out.series[0].lines.isEmpty());
  CHECK(out.series[0].markers.isEmpty());
}

TEST_CASE("a drawing's points are bounded by its width, not by the samples",
          "[app][chart][chart_drawing]") {
  const auto points = [](std::size_t count) {
    const auto drawing =
        Scene{content_from({{.step = 1min, .count = count}})}.draw();
    qsizetype n = 0;
    for (const auto& line : drawing.series[0].lines) {
      n += line.size();
    }
    return n;
  };
  // Four a column, one past each end, and the grid may start inside a column
  // (view::decimate).
  CHECK(points(20'000) <= (4 * 441) + 2);
  CHECK(points(200'000) <= (4 * 441) + 2);
}

// ---- The overview ----

TEST_CASE("the overview spans everything, on the first pane's axis",
          "[app][chart][chart_drawing]") {
  const auto content = content_from(gauge_specs());
  const auto overview = overview_of(content, {true, true, true});
  REQUIRE(overview.series.size() == 3);
  CHECK(overview.series[0].lines.size() == 1);
  CHECK(overview.series[1].lines.size() == 1);
  CHECK(overview.series[2].lines.isEmpty());  // another axis
  CHECK(overview.series[0].lines.front().front().x() == x_ms(t0));
  CHECK(overview.series[0].lines.front().back().x() == x_ms(t0 + 72h));
  // Every value of the span fits, 0 m to 0.546 m.
  CHECK(overview.axis.min_value <= 0.0);
  CHECK(overview.axis.min_value > -0.1);
  CHECK(overview.axis.max_value >= 0.546);
  CHECK(overview.axis.max_value < 0.65);

  // With all hidden the dates stay, as the time axis' ticks do.
  const app::Overview dates_alone = overview_of(content, {false, false, false});
  CHECK(dates_alone.series.empty());
  CHECK(dates_alone.dates.size() == overview.dates.size());
  CHECK_FALSE(dates_alone.dates.isEmpty());
  CHECK(overview_of(content, {true, true, true}, 0.0).series.empty());
  CHECK(overview_of({}, {}).series.empty());
}

TEST_CASE("the overview has the span's dates under it",
          "[app][chart][chart_drawing]") {
  // Dec 19 00:00 to Dec 22 00:00, the last sample's.
  const auto dates_of = [](const app::ChartContent& content, double width_px) {
    QStringList out;
    for (const app::OverviewDate& date :
         overview_of(content, {true}, width_px).dates) {
      out << QStringLiteral("%1 at %2")
                 .arg(date.label)
                 .arg(std::lround(date.x));
    }
    return out;
  };
  const auto days = content_from({gauge_specs()[0]});
  CHECK(dates_of(days, 600.0) == QStringList{"Dec 19 at 0", "Dec 20 at 200",
                                             "Dec 21 at 400", "Dec 22 at 600"});
  // Too few pixels for a label each.
  CHECK(dates_of(days, 90.0).size() == 1);
  // A morning names no date.
  auto morning = gauge_specs()[0];
  morning.begin = t0 + 1h;
  morning.count = 50;
  CHECK(dates_of(content_from({morning}), 600.0).isEmpty());
}
