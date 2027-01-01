// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The compared stations' chart (mov/app/compare_chart_feed.hpp;
// docs/chart-design.md §6.3): the lines of the members that have data, under
// one measure, in one zone and one system of units; what the window does as
// members come and go; and who is shown, from the set to the chart and back.

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "compare_data_rig.hpp"
#include "details_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/app/compare_chart_feed.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/test/global_pool.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/time_range_strings.hpp"
#include "mov/test/time_zone.hpp"
#include "mov/view/axis_key.hpp"
#include "mov/view/chart_span.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/viewport.hpp"

namespace {

using mov::app::ChartSeries;
using mov::app::CompareChartFeed;
using mov::app::CompareData;
using mov::app::Drawn;
using mov::app::Fetching;
using mov::app::MemberId;
using mov::app::PaneLayout;
using mov::test::GlobalPool;
using mov::test::must;
using mov::test::app::Coops;
using mov::test::app::Ndbc;
using mov::test::app::pensacola;
using mov::test::app::project_station;
using mov::test::app::ref;
using mov::test::app::river;
using mov::test::app::test_now;
using mov::test::providers::answer;
using mov::test::providers::any_buoy;
using mov::test::providers::coops_answer;
using mov::test::providers::FakeResponse;
using mov::test::providers::FakeTransport;
using mov::test::providers::Hang;
using mov::test::providers::HttpRequest;
using mov::test::providers::is_coops;
using mov::view::SeriesMeasure;
namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;

const auto panama_city = [] { return ref<Coops>("8729108"); };
const auto buoy = [](int n) { return ref<Ndbc>(std::to_string(42000 + n)); };

/// The members' fetches with their chart.
struct Rig : mov::test::app::CompareDataRig {
  /// Pensacola with observations and predictions, Panama City with predictions
  /// only, both at MSL.
  explicit Rig(FakeTransport::Script script)
      : CompareDataRig{std::move(script)} {
    layers.install<Coops>(
        mov::test::app::layer_of<Coops>(mov::test::app::catalog_of<Coops>(
            mov::test::app::catalog_text("noaa_coops", R"(
{"id": "8729840", "name": "Pensacola", "lon": -87.2112, "lat": 30.4044,
 "coops": {"observed": ["six_minute"], "predictions": "any_interval",
           "datums_offered": ["MSL", "MLLW"], "datums": {"MLLW": -0.188}}},
{"id": "8729108", "name": "Panama City", "lon": -85.6669, "lat": 30.1523,
 "coops": {"predictions": "any_interval",
           "datums_offered": ["MSL", "MLLW"], "datums": {"MLLW": -0.2}}})"))));
    QObject::connect(chart, &app::Chart::contentChanged, &context,
                     [this] { ++contents; });
  }

  [[nodiscard]] const app::ChartContent& content() const {
    return chart->content();
  }
  /// "A Pensacola": the lines, in order.
  [[nodiscard]] QStringList lines() const {
    QStringList out;
    for (const ChartSeries& s : content().series()) {
      out << s.color.letter() + QLatin1Char(' ') + s.label;
    }
    return out;
  }
  /// The letters of the lines that are shown, "AC".
  [[nodiscard]] QString shown() const {
    QString out;
    for (std::size_t i = 0; i < content().series().size(); ++i) {
      if (chart->visibility()[i]) {
        out += content().series()[i].color.letter();
      }
    }
    return out;
  }
  /// Each line's debut, in order.
  [[nodiscard]] std::vector<int> debuts() const {
    return core::to_vector(content().series() |
                           std::views::transform([](const ChartSeries& s) {
                             return must(s.debut).serial;
                           }));
  }
  [[nodiscard]] core::TimeRange window() const {
    return must(chart->viewport()).window();
  }
  /// Zooms in on the first quarter of the span.
  core::TimeRange zoom() const {
    chart->zoomAt(0.0, 0.25);
    REQUIRE_FALSE(must(chart->viewport()).at_full_span());
    return window();
  }

  void remove_all() {
    for (const auto& member : app::CompareSet::Members{set.members()}) {
      if (member) {
        set.remove(member->id);
      }
    }
  }

  int contents = 0;
  CompareChartFeed feed{{.set = set,
                         .data = *compare,
                         .display = display,
                         .stations = {.catalogs = layers, .projects = projects},
                         .pairs = pairs},
                        time,
                        time};
  app::Chart* chart = feed.chart();
};

}  // namespace

// ---- The lines ----

TEST_CASE("each member with data has a line, in its slot's color",
          "[app][compare_chart]") {
  Rig rig{answer};
  CHECK(rig.content().series().empty());
  rig.add(pensacola());
  rig.add(panama_city());
  rig.add(river());
  rig.turn();
  CHECK(rig.content().series().empty());  // all of them load
  REQUIRE(rig.land());
  // Panama City has predictions only.
  CHECK(rig.lines() == QStringList{QStringLiteral("A Pensacola"),
                                   QStringLiteral("B Panama City (predicted)"),
                                   QStringLiteral("C USGS-01646500")});
  const auto series = rig.content().series();
  CHECK(series[0].owner == pensacola());
  CHECK(series[0].series->role() == view::SeriesRole::observed);
  CHECK(series[1].series->role() == view::SeriesRole::predicted);
  // It is the display's own series, not a copy.
  CHECK(series[0].series.get() ==
        rig.ready(must(rig.set.members()[0]).id).shown->series().series.data());
  // The two gauges share MSL; the site has its own zero.
  CHECK(rig.content().panes(PaneLayout::overlay).size() == 2);
  CHECK(rig.content().panes(PaneLayout::stacked).size() == 3);
  // What was asked for is shown, though no value reaches its end.
  CHECK(must(rig.content().span()).end() ==
        must(app::instants_of(rig.range())).end());
}

TEST_CASE("all six members have a line", "[app][compare_chart]") {
  Rig rig{any_buoy};
  for (int n = 1; n <= 6; ++n) {
    rig.landed(buoy(n));
  }
  CHECK(rig.shown() == QStringLiteral("ABCDEF"));
}

TEST_CASE("members that load change nothing on the chart",
          "[app][compare_chart]") {
  Rig rig{answer};
  rig.landed(pensacola());
  CHECK(rig.contents == 1);
  const MemberId second = rig.add(panama_city());
  rig.turn();
  REQUIRE(rig.shows<Fetching>(second));
  CHECK(rig.contents == 1);
  REQUIRE(rig.land());
  CHECK(rig.contents == 2);
}

TEST_CASE("a member that leaves takes its line, and no other color",
          "[app][compare_chart]") {
  Rig rig{answer};
  const MemberId a = rig.landed(pensacola());
  const MemberId b = rig.landed(panama_city());
  rig.set.remove(a);
  CHECK(rig.lines() ==
        QStringList{QStringLiteral("B Panama City (predicted)")});
  rig.set.remove(b);
  CHECK(rig.content().series().empty());
  CHECK_FALSE(rig.chart->viewport());
}

TEST_CASE("a feed made late has the lines there are", "[app][compare_chart]") {
  Rig rig{answer};
  rig.set.set_shown(rig.landed(pensacola()), false);
  CompareChartFeed late{
      {.set = rig.set,
       .data = *rig.compare,
       .display = rig.display,
       .stations = {.catalogs = rig.layers, .projects = rig.projects},
       .pairs = rig.pairs},
      rig.time,
      rig.time};
  CHECK(late.chart()->content().series().size() == 1);
  CHECK(late.chart()->visibility() == std::vector{false});
  // It knows the range they are of too: over it, fetched again, the window
  // stays.
  late.chart()->zoomAt(0.5, 0.25);
  const core::TimeRange zoomed = must(late.chart()->viewport()).window();
  rig.time.advance(1h);
  rig.compare->refresh();
  rig.turn();
  REQUIRE(rig.land());
  CHECK(must(late.chart()->viewport()).window() == zoomed);
}

TEST_CASE("a catalog that lands names the lines", "[app][compare_chart]") {
  Rig rig{any_buoy};
  const MemberId id = rig.landed(buoy(1));
  CHECK(rig.lines() == QStringList{QStringLiteral("A 42001")});
  rig.set.set_shown(id, false);
  const core::TimeRange zoomed = rig.zoom();
  rig.layers.install<
      Ndbc>(mov::test::app::layer_of<
            Ndbc>(mov::test::app::catalog_of<Ndbc>(mov::test::app::catalog_text(
      "ndbc", "2026-10-01T00:00:00Z",
      R"({"id":"42001","name":"Mid Gulf","lon":-89.6,"lat":25.9,"ndbc":{"platform_type":"buoy"}})"))));
  CHECK(rig.lines() == QStringList{QStringLiteral("A Mid Gulf")});
  CHECK(rig.shown().isEmpty());
  CHECK(rig.window() == zoomed);
}

// ---- The measure ----

TEST_CASE("another measure draws another series, and fetches nothing",
          "[app][compare_chart]") {
  Rig rig{any_buoy};
  rig.landed(pensacola());
  rig.landed(panama_city());
  rig.landed(buoy(1));
  const std::size_t sent = rig.sent();
  std::vector<QStringList> told;
  QObject::connect(&rig.feed, &CompareChartFeed::measureChanged, &rig.context,
                   [&] { told.push_back(rig.lines()); });
  CHECK(rig.feed.measure() == mov::view::Measure{SeriesMeasure::observed});
  CHECK(rig.content().series().size() == 3);

  rig.feed.set_measure(SeriesMeasure::predicted);
  // Asked for, a prediction needs no remark. The buoy has none: it sits out.
  const QStringList predicted{QStringLiteral("A Pensacola"),
                              QStringLiteral("B Panama City")};
  CHECK(rig.lines() == predicted);
  rig.feed.set_measure(SeriesMeasure::residual);
  CHECK(rig.lines() == QStringList{QStringLiteral("A Pensacola")});
  CHECK(rig.content().series()[0].series->role() == view::SeriesRole::residual);
  // The chart has followed when it is told; the same again is no change.
  rig.feed.set_measure(SeriesMeasure::residual);
  CHECK(told ==
        std::vector{predicted, QStringList{QStringLiteral("A Pensacola")}});
  CHECK(rig.sent() == sent);
}

// ---- The window ----

TEST_CASE("compare_policy: the window stays over the time it was left on",
          "[app][compare_chart]") {
  Rig rig{answer};
  rig.landed(pensacola());
  rig.landed(panama_city());
  rig.zoom();
  const app::ChartState left = must(rig.chart->state());
  std::vector<ChartSeries> next{rig.content().series().begin(),
                                rig.content().series().end()};
  next[0].starts_visible = false;
  const auto policy = [&next](const std::optional<app::LastCompareChart>& last,
                              const app::ComparedTime& of) {
    return app::compare_policy(last, of, next);
  };
  const auto span = mov::test::providers::span;
  const app::ComparedTime day{
      .asked =
          core::Latest{.span = core::WindowSpan::of<1, std::chrono::days>()},
      .instants = span(test_now() - 24h, test_now())};
  const app::LastCompareChart last{.of = day, .state = left};

  const app::ContentPolicy same = policy(last, day);
  REQUIRE(std::holds_alternative<app::Restore>(same));
  const app::ChartState& kept = std::get<app::Restore>(same).state;
  CHECK(kept.viewport == left.viewport);
  CHECK(kept.keyed == left.keyed);
  // Who is shown is the set's to say, not the chart's before.
  CHECK(kept.visible == std::vector{false, true});

  app::ComparedTime later = day;
  later.instants = span(test_now() - 23h, test_now() + 1h);
  CHECK(std::holds_alternative<app::Restore>(policy(last, later)));
  app::ComparedTime by_dates = day;
  by_dates.asked = core::Between{must(day.instants)};
  CHECK(std::holds_alternative<app::Restore>(policy(last, by_dates)));

  const auto other = span(test_now() - 48h, test_now());
  CHECK(std::holds_alternative<app::Reset>(
      policy(last, {.asked = core::Between{other}, .instants = other})));
  // Files' data, all of them, and back.
  CHECK(std::holds_alternative<app::Reset>(policy(last, {})));
  CHECK(std::holds_alternative<app::Reset>(
      policy(app::LastCompareChart{.of = {}, .state = left}, day)));
  CHECK(std::holds_alternative<app::Restore>(
      policy(app::LastCompareChart{.of = {}, .state = left}, {})));
  CHECK(std::holds_alternative<app::Reset>(policy(std::nullopt, day)));
}

TEST_CASE("the window stays as members land, leave and change",
          "[app][compare_chart]") {
  Rig rig{answer};
  const MemberId first = rig.landed(pensacola());
  CHECK(must(rig.chart->viewport()).at_full_span());
  const core::TimeRange zoomed = rig.zoom();

  rig.landed(river());
  CHECK(rig.window() == zoomed);
  rig.feed.set_measure(SeriesMeasure::predicted);
  CHECK(rig.window() == zoomed);
  // Nobody has a residual but Pensacola, and without it nobody: an empty
  // chart has no window, and gets this one back.
  rig.feed.set_measure(SeriesMeasure::residual);
  CHECK(rig.window() == zoomed);
  rig.set.remove(first);
  CHECK_FALSE(rig.chart->viewport());
  rig.feed.set_measure(SeriesMeasure::observed);
  CHECK(rig.window() == zoomed);
}

// Its line draws in from the left (decision 144).
TEST_CASE("a compared line is new to the chart when its own data land",
          "[app][compare_chart][debut]") {
  Rig rig{answer};
  rig.landed(pensacola());
  const std::vector<int> alone = rig.debuts();
  REQUIRE(alone.size() == 1);
  CHECK(rig.chart->unseenDebuts() == QList<int>{alone[0]});
  rig.chart->seeDebuts();

  // The second leaves the first one's as it is.
  rig.landed(panama_city());
  const std::vector<int> both = rig.debuts();
  REQUIRE(both.size() == 2);
  CHECK(both[0] == alone[0]);
  CHECK(both[1] > alone[0]);
  CHECK(rig.chart->unseenDebuts() == QList<int>{both[1]});
  rig.chart->seeDebuts();

  SECTION("not another measure") {
    rig.feed.set_measure(SeriesMeasure::predicted);
    rig.turn();
    CHECK(rig.debuts() == both);
  }
  SECTION("not other units") {
    rig.display.chooseUnits(1);
    REQUIRE(rig.land());
    CHECK(rig.debuts() == both);
  }
  SECTION("not a refresh") {
    rig.time.advance(6min);
    rig.compare->refresh();
    rig.turn();
    REQUIRE(rig.land());
    CHECK(rig.debuts() == both);
  }
  SECTION("another range: every line") {
    rig.compare->set_range(core::Between{
        mov::test::providers::span(test_now() - 51h, test_now() - 3h)});
    CHECK(rig.debuts() == both);
    rig.time.advance(CompareData::range_settle);
    rig.turn();
    REQUIRE(rig.land());
    const std::vector<int> anew = rig.debuts();
    REQUIRE(anew.size() == 2);
    CHECK(std::ranges::min(anew) > both[1]);
  }
}

TEST_CASE("the same range fetched again leaves the window as it was",
          "[app][compare_chart]") {
  Rig rig{answer};
  const MemberId first = rig.landed(pensacola());
  rig.landed(panama_city());
  // Inside the span, and still so when that has moved by six minutes.
  rig.zoom();
  const auto begin = must(rig.content().span()).begin() + 9min;
  rig.chart->panStartTo(begin.time_since_epoch().count());
  const core::TimeRange zoomed = rig.window();
  REQUIRE(zoomed.begin() == begin);
  app::ChartSurface& panel = *rig.chart->panel();
  panel.setGeometry({.width_px = 440.0, .pane_heights_px = {140.0}});
  panel.setActive(true);
  rig.turn();
  panel.stepCursor(1);
  const core::Time keyed = must(panel.keyed());
  REQUIRE(rig.window() == zoomed);
  rig.time.advance(6min);
  rig.compare->refresh();
  rig.turn();
  // The lines stay until the newer ones are here.
  CHECK(rig.content().series().size() == 2);
  REQUIRE(rig.land());
  CHECK(rig.content().series().size() == 2);
  CHECK(rig.window() == zoomed);
  CHECK(panel.keyed() == keyed);

  // As it does when a member leaves.
  rig.set.remove(first);
  CHECK(rig.window() == zoomed);
}

TEST_CASE("the keyboard's crosshair waits for a line that is shown",
          "[app][compare_chart]") {
  bool late = false;
  Rig rig{[&late](const HttpRequest& r) {
    return late and is_coops(r) ? FakeResponse{.when = Hang{}} : answer(r);
  }};
  rig.landed(pensacola());
  const MemberId hidden = rig.landed(river());
  rig.set.set_shown(hidden, false);
  app::ChartSurface& panel = *rig.chart->panel();
  panel.setGeometry({.width_px = 440.0, .pane_heights_px = {140.0}});
  panel.setActive(true);
  rig.turn();
  panel.stepCursor(1);
  const core::Time keyed = must(panel.keyed());

  // On another datum, which only the gauge has: the hidden one stays.
  late = true;
  rig.layers.install<Coops>(
      mov::test::app::layer_of<Coops>(mov::test::app::catalog_of<Coops>(
          mov::test::app::catalog_text("noaa_coops", R"(
{"id": "8729840", "name": "Pensacola", "lon": -87.2112, "lat": 30.4044,
 "coops": {"observed": ["six_minute"], "datums_offered": ["MLLW"],
           "datums": {"MLLW": -0.188}}})"))));
  rig.turn();
  REQUIRE(rig.shows<Drawn>(hidden));
  REQUIRE(rig.content().series().size() == 1);
  REQUIRE(rig.shown().isEmpty());
  rig.turn();
  CHECK_FALSE(panel.cursor().shown);

  std::ranges::for_each(
      rig.fake.log->requests | std::views::filter(is_coops),
      [&rig](const HttpRequest& r) {
        // False for those answered before.
        static_cast<void>(rig.fake.transport->complete(
            r.url.toString(QUrl::FullyEncoded), coops_answer(r)));
      });
  late = false;
  REQUIRE(rig.land());
  REQUIRE(rig.shown() == QStringLiteral("A"));
  rig.turn();
  CHECK(panel.cursor().keyed);
  CHECK(panel.keyed() == keyed);
}

TEST_CASE("another range, and another set, show their whole span",
          "[app][compare_chart]") {
  Rig rig{answer};
  const MemberId id = rig.landed(pensacola());
  rig.zoom();
  SECTION("another range") {
    const auto range =
        mov::test::providers::span(test_now() - 51h, test_now() - 3h);
    rig.compare->set_range(core::Between{range});
    // Until it settles the lines of the range before stay.
    CHECK(rig.content().series().size() == 1);
    rig.time.advance(CompareData::range_settle);
    rig.turn();
    REQUIRE(rig.land());
    CHECK(rig.window() == range);
  }
  SECTION("the set emptied and filled again") {
    rig.set.remove(id);
    rig.landed(panama_city());
  }
  SECTION("the set emptied while it had no line, and filled again") {
    rig.landed(panama_city());
    rig.set.remove(id);
    rig.feed.set_measure(SeriesMeasure::residual);
    REQUIRE(rig.content().series().empty());
    rig.remove_all();
    rig.landed(pensacola());
    CHECK(rig.content().series().size() == 1);
  }
  CHECK(must(rig.chart->viewport()).at_full_span());
}

TEST_CASE("files' stations alone show all their data, beside a gauge its range",
          "[app][compare_chart]") {
  Rig rig{answer};
  const auto file = project_station(rig);
  const MemberId storm = rig.landed(file);
  // 42 minutes of July 2015, and the set's range is the last day.
  const core::TimeRange own =
      must(view::samples_span(rig.content().series()[0].series->series()));
  REQUIRE(own.end() < test_now() - 24h);
  CHECK(rig.content().span() == own);
  CHECK(must(rig.chart->viewport()).at_full_span());

  // At once, before the gauge's data are there.
  const MemberId gauge = rig.add(pensacola());
  CHECK(rig.content().series().empty());
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.lines() == QStringList{QStringLiteral("B Pensacola")});
  CHECK(rig.content().span() == rig.compare->covered());
  CHECK(must(rig.chart->viewport()).at_full_span());
  CHECK(rig.shows<app::Elsewhere>(storm));

  SECTION("a range that holds them shows them, whole") {
    rig.zoom();
    const auto range =
        mov::test::providers::span(own.begin() - 1h, own.end() + 1h);
    rig.compare->set_range(core::Between{range});
    rig.time.advance(CompareData::range_settle);
    // The file's line is there while the gauge loads.
    CHECK(rig.content().series().size() == 1);
    CHECK(rig.content().series()[0].owner == view::StationRef{file});
    CHECK(rig.window() == range);
    REQUIRE(rig.land());
    CHECK(rig.window() == range);
  }
  SECTION("the gauge leaves") {
    rig.zoom();
    rig.set.remove(gauge);
    CHECK(rig.content().span() == own);
    CHECK(must(rig.chart->viewport()).at_full_span());
  }
}

TEST_CASE("two stations of one file share an axis, whatever it leaves out",
          "[app][compare_chart][regression]") {
  Rig rig{answer};
  const auto panes = [&rig](PaneLayout layout) {
    QStringList titles;
    std::ranges::transform(
        rig.content().panes(layout), std::back_inserter(titles),
        [&rig](const view::AxisGroup& pane) {
          return app::chart_words::pane_title(rig.content(), pane);
        });
    return titles;
  };
  const auto both_of = [&rig](view::LayerId layer) {
    rig.landed(view::ProjectStationRef{.layer = layer, .station = 0});
    rig.landed(view::ProjectStationRef{.layer = layer, .station = 1});
  };
  SECTION("one that names a water level in its first two lines") {
    both_of(mov::test::app::add_project(
        rig.projects, "io/imeds/mllw_small.imeds", QStringLiteral("mllw")));
    CHECK(rig.content().series().size() == 2);
    CHECK(panes(PaneLayout::overlay) == QStringList{"Water level"});
    CHECK(panes(PaneLayout::stacked) ==
          QStringList{"Water level", "Water level"});
  }
  SECTION("one that says nothing, and another one apart") {
    const auto add_gauges = [&rig](const char* name) {
      return mov::test::app::add_table(rig.projects,
                                       mov::test::app::gauges_without_a_word(),
                                       QString::fromLatin1(name));
    };
    both_of(add_gauges("first"));
    CHECK(rig.content().series().size() == 2);
    CHECK(panes(PaneLayout::overlay) == QStringList{"Values"});
    both_of(add_gauges("second"));
    CHECK(rig.content().series().size() == 4);
    CHECK(panes(PaneLayout::overlay) == QStringList{"Values", "Values"});
  }
}

TEST_CASE("a layer's line style is its member's line's, in the same window",
          "[app][compare_chart]") {
  Rig rig{answer};
  const view::StationRef file = view::ProjectStationRef{
      .layer = mov::test::app::add_table(rig.projects,
                                         mov::test::app::run_of_five_days(),
                                         QStringLiteral("run")),
      .station = 0};
  rig.landed(file);
  const core::TimeRange zoomed = rig.zoom();
  const std::size_t sent = rig.sent();
  const ChartSeries before = rig.content().series()[0];
  CHECK(app::pattern_of(before) == view::LinePattern::solid);
  const int contents = rig.contents;
  rig.projects.setLineStyle(0, 1);
  CHECK(rig.contents == contents + 1);
  const ChartSeries& after = rig.content().series()[0];
  CHECK(app::pattern_of(after) == view::LinePattern::long_dashes);
  // The same line otherwise: its data, letter, color and name.
  CHECK(after.series == before.series);
  CHECK(after.color == before.color);
  CHECK(after.label == before.label);
  CHECK(after.debut == before.debut);
  CHECK(rig.window() == zoomed);
  CHECK(rig.sent() == sent);
}

// ---- The zone ----

TEST_CASE("another zone is the chart's at once", "[app][compare_chart]") {
  Rig rig{answer};
  rig.set_zone("America/Chicago");
  rig.landed(pensacola());
  const core::Time shown = test_now() - 2h;
  CHECK(rig.content().zone().clock_at(shown).abbreviation == "CDT");
  const core::TimeRange zoomed = rig.zoom();
  const int contents = rig.contents;
  rig.set_zone("UTC");
  CHECK(rig.content().zone().clock_at(shown).abbreviation == "UTC");
  CHECK(rig.window() == zoomed);
  CHECK(rig.contents == contents + 1);
}

TEST_CASE(
    "the zone table knows a day more than the range, whichever was before",
    "[app][compare_chart]") {
  Rig rig{answer};
  rig.set_zone("America/Chicago");
  rig.landed(pensacola());
  const core::Time now = test_now();
  const auto span = mov::test::providers::span;
  // Farther back, a part of that, and one that begins inside it and ends later.
  for (const core::TimeRange range :
       {span(now - 240h, now - 48h), span(now - 120h, now - 96h),
        span(now - 100h, now - 2h)}) {
    rig.compare->set_range(core::Between{range});
    rig.time.advance(CompareData::range_settle);
    rig.turn();
    REQUIRE(rig.land());
    CHECK(rig.content().span() == range);
    CHECK(rig.content().zone().covers().contains(
        span(range.begin() - 24h, range.end() + 24h)));
  }
}

#ifndef _WIN32
// Windows takes the system's zone from its settings, not from TZ.
TEST_CASE("the system's zone changes, and the next lines are read in it",
          "[app][compare_chart]") {
  Rig rig{answer};
  const auto name = [&rig] {
    return rig.content().zone().clock_at(test_now() - 2h).abbreviation;
  };
  const mov::test::ScopedTimeZone chicago{"America/Chicago"};
  rig.landed(pensacola());
  CHECK(name() == "CDT");
  const mov::test::ScopedTimeZone tokyo{"Asia/Tokyo"};
  rig.landed(panama_city());
  // In American English macOS has no abbreviation for this zone.
#ifdef __APPLE__
  CHECK(name() == "UTC+09:00");
#else
  CHECK(name() == "JST");
#endif
}
#endif

// ---- The units ----

TEST_CASE("other units reach all lines together", "[app][compare_chart]") {
  const GlobalPool pool{1};
  Rig rig{answer};
  rig.landed(pensacola());
  rig.landed(panama_city());
  const core::TimeRange zoomed = rig.zoom();
  // The unit of every line, at each new content.
  std::vector<std::vector<std::optional<core::Unit>>> units;
  const auto look = [&] {
    units.emplace_back();
    for (const ChartSeries& s : rig.content().series()) {
      units.back().push_back(s.series->series().meta().unit());
    }
  };
  look();
  const std::vector metres = units[0];
  QObject::connect(rig.chart, &app::Chart::contentChanged, &rig.context, look);
  rig.display.chooseUnits(1);
  const auto current = [&](std::size_t slot) {
    return rig.ready(must(rig.set.members()[slot]).id).inputs == rig.inputs();
  };
  REQUIRE(
      mov::test::drive_until([&] { return current(0) and current(1); }, 30s));
  REQUIRE(units.size() == 2);
  CHECK(units[0] == metres);
  CHECK(units[1] ==
        std::vector<std::optional<core::Unit>>(2, core::LengthUnit::foot));
  CHECK(rig.content().panes(PaneLayout::overlay).size() == 1);
  CHECK(rig.window() == zoomed);
}

TEST_CASE("a member that leaves while the units change takes its line along",
          "[app][compare_chart]") {
  GlobalPool pool{1};
  Rig rig{answer};
  const MemberId a = rig.landed(pensacola());
  rig.landed(panama_city());
  pool.hold(1);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 10s));
  rig.display.chooseUnits(1);
  rig.set.remove(a);
  CHECK(rig.lines() ==
        QStringList{QStringLiteral("B Panama City (predicted)")});
  pool.release();
  REQUIRE(mov::test::drive_until(
      [&] {
        return rig.content().series()[0].series->series().meta().unit() ==
               core::Unit{core::LengthUnit::foot};
      },
      30s));
}

TEST_CASE("a member that lands while the units change waits for the others",
          "[app][compare_chart]") {
  const GlobalPool pool{1};
  Rig rig{answer};
  const MemberId first = rig.landed(pensacola());
  rig.landed(panama_city());
  rig.landed(river());
  rig.set.remove(first);
  // Its slot is free, and displays are made in slot order: the newcomer's
  // comes before the others'.
  const MemberId newcomer = rig.add(pensacola());
  bool chosen = false;
  QObject::connect(
      rig.compare.get(), &CompareData::stateChanged, &rig.context,
      [&](MemberId id) {
        if (id == newcomer and not chosen and rig.shows<app::Displaying>(id)) {
          chosen = true;
          rig.display.chooseUnits(1);
        }
      });
  std::vector<QStringList> told;
  QObject::connect(rig.chart, &app::Chart::contentChanged, &rig.context,
                   [&] { told.push_back(rig.lines()); });
  bool alone = false;
  QObject::connect(rig.compare.get(), &CompareData::stateChanged, &rig.context,
                   [&](MemberId id) {
                     alone |= id == newcomer and rig.shows<Drawn>(id) and
                              rig.lines().size() == 2;
                   });
  rig.turn();
  REQUIRE(rig.land());
  REQUIRE(chosen);
  REQUIRE(mov::test::drive_until([&] { return rig.lines().size() == 3; }, 30s));
  CHECK(alone);  // it had landed, and had no line yet
  CHECK(told.size() == 1);
}

TEST_CASE("another measure while the units change takes the old one's lines",
          "[app][compare_chart]") {
  GlobalPool pool{1};
  Rig rig{answer};
  rig.landed(pensacola());
  rig.landed(panama_city());
  const core::TimeRange zoomed = rig.zoom();
  std::vector<QStringList> told;
  QObject::connect(&rig.feed, &CompareChartFeed::measureChanged, &rig.context,
                   [&] { told.push_back(rig.lines()); });
  pool.hold(1);
  REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 10s));
  rig.display.chooseUnits(1);
  CHECK(rig.lines().size() == 2);
  rig.feed.set_measure(SeriesMeasure::predicted);
  CHECK(told == std::vector{QStringList{}});
  pool.release();
  REQUIRE(mov::test::drive_until([&] { return rig.lines().size() == 2; }, 30s));
  CHECK(rig.content().series()[0].series->role() ==
        view::SeriesRole::predicted);
  CHECK(rig.content().series()[0].series->series().meta().unit() ==
        core::Unit{core::LengthUnit::foot});
  CHECK(rig.window() == zoomed);
}

// ---- Who is shown ----

TEST_CASE("hiding goes by the member, not by the line's place",
          "[app][compare_chart]") {
  Rig rig{answer};
  const MemberId a = rig.landed(pensacola());
  const MemberId b = rig.landed(panama_city());
  const MemberId c = rig.landed(river());
  rig.set.remove(a);  // B is line 0 now, and C line 1
  SECTION("from the set") {
    rig.set.set_shown(b, false);
    CHECK(rig.shown() == QStringLiteral("C"));
  }
  SECTION("from the chart") {
    rig.chart->setVisible(1, false);
    CHECK(rig.set.find(b)->shown);
    CHECK_FALSE(rig.set.find(c)->shown);
    CHECK(rig.shown() == QStringLiteral("B"));
  }
}

TEST_CASE("a member's line may be of another station's data",
          "[app][compare_chart]") {
  GlobalPool pool{1};
  Rig rig{answer};
  const MemberId a = rig.landed(pensacola());
  const MemberId b = rig.landed(panama_city());
  // B's line, as it would be with the data of a station that is no member.
  std::vector<ChartSeries> lines =
      core::to_vector(std::views::all(rig.content().series()));
  lines[1].owner = river();
  rig.chart->set_content(
      app::content_in_zone(std::move(lines), rig.display.time_zone(),
                           rig.content().span()),
      app::Reset{});
  SECTION("hidden in the chart, it hides the member") {
    rig.chart->setVisible(1, false);
    CHECK(rig.set.find(a)->shown);
    CHECK_FALSE(rig.set.find(b)->shown);
  }
  SECTION("a member hidden in the set hides it") {
    rig.set.set_shown(b, false);
    CHECK(rig.shown() == QStringLiteral("A"));
  }
  SECTION("it stays while the units change") {
    pool.hold(1);
    REQUIRE(mov::test::drive_until([&] { return pool.holding() == 1; }, 10s));
    rig.display.chooseUnits(1);
    REQUIRE(rig.feed.units_are_changing());
    REQUIRE(rig.shown() == QStringLiteral("AB"));
    CHECK(rig.content().series()[1].owner == river());
    pool.release();
    REQUIRE(mov::test::drive_until(
        [&] { return not rig.feed.units_are_changing(); }, 30s));
  }
}

TEST_CASE("a member hidden in the set has a hidden line",
          "[app][compare_chart]") {
  Rig rig{answer};
  const MemberId a = rig.add(pensacola());
  const MemberId b = rig.add(panama_city());
  rig.set.set_shown(b, false);  // while it loads
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.shown() == QStringLiteral("A"));
  rig.set.set_shown(a, false);
  CHECK(rig.shown().isEmpty());
  rig.set.set_shown(b, true);
  CHECK(rig.shown() == QStringLiteral("B"));
  // A line of another measure is another series, and the same member.
  rig.feed.set_measure(SeriesMeasure::predicted);
  CHECK(rig.shown() == QStringLiteral("B"));
  CHECK(rig.contents == 3);
}

TEST_CASE("a member hidden during a refresh stays hidden",
          "[app][compare_chart]") {
  Rig rig{answer};
  const MemberId a = rig.landed(pensacola());
  rig.time.advance(1h);
  rig.compare->refresh();
  REQUIRE(rig.content().series().size() == 1);
  rig.set.set_shown(a, false);
  rig.turn();
  REQUIRE(rig.land());
  REQUIRE(rig.content().series().size() == 1);
  CHECK(rig.shown().isEmpty());
}

TEST_CASE("a line hidden in the chart hides its member",
          "[app][compare_chart]") {
  Rig rig{answer};
  const MemberId a = rig.landed(pensacola());
  const MemberId b = rig.landed(panama_city());
  std::vector<MemberId> told;
  QObject::connect(&rig.set, &app::CompareSet::shownChanged, &rig.context,
                   [&](MemberId id) { told.push_back(id); });
  int changes = 0;
  QObject::connect(rig.chart, &app::Chart::visibilityChanged, &rig.context,
                   [&] { ++changes; });
  // As the box in the expanded chart's legend does.
  rig.chart->setVisible(1, false);
  CHECK(rig.set.find(a)->shown);
  CHECK_FALSE(rig.set.find(b)->shown);
  CHECK(told == std::vector{b});
  CHECK(changes == 1);
  // It stays hidden when another lands.
  rig.landed(river());
  CHECK(rig.shown() == QStringLiteral("AC"));
  rig.chart->setVisible(1, true);
  CHECK(rig.set.find(b)->shown);
}

TEST_CASE(
    "a member hidden while another's hiding is told of leaves both hidden",
    "[app][compare_chart]") {
  Rig rig{answer};
  const MemberId a = rig.landed(pensacola());
  const MemberId b = rig.landed(panama_city());
  // It hears of a change before the feed below does.
  QObject::connect(&rig.set, &app::CompareSet::shownChanged, &rig.context,
                   [&](MemberId id) {
                     if (id == a) {
                       rig.set.set_shown(b, false);
                     }
                   });
  CompareChartFeed later{
      {.set = rig.set,
       .data = *rig.compare,
       .display = rig.display,
       .stations = {.catalogs = rig.layers, .projects = rig.projects},
       .pairs = rig.pairs},
      rig.time,
      rig.time};
  // The rig's own feed heard first, and would hide the fault.
  QObject::disconnect(&rig.set, nullptr, &rig.feed, nullptr);
  int told = 0;
  QObject::connect(&rig.set, &app::CompareSet::shownChanged, &rig.context,
                   [&told] { ++told; });
  rig.set.set_shown(a, false);
  CHECK(told == 2);
  CHECK_FALSE(rig.set.find(a)->shown);
  CHECK_FALSE(rig.set.find(b)->shown);
  CHECK(later.chart()->visibility() == std::vector{false, false});
}

TEST_CASE("the set's highlighted member stands out on the chart",
          "[app][compare_chart]") {
  Rig rig{answer};
  rig.add(pensacola());
  const MemberId b = rig.add(panama_city());
  int told = 0;
  QObject::connect(rig.chart, &app::Chart::highlightedChanged, &rig.context,
                   [&told] { ++told; });
  // Before it has a line, and over a content that lands.
  rig.set.highlight(b);
  CHECK(rig.chart->highlightedLetter() == QStringLiteral("B"));
  rig.turn();
  REQUIRE(rig.land());
  CHECK(rig.chart->highlightedLetter() == QStringLiteral("B"));
  CHECK(told == 1);
  CompareChartFeed late{
      {.set = rig.set,
       .data = *rig.compare,
       .display = rig.display,
       .stations = {.catalogs = rig.layers, .projects = rig.projects},
       .pairs = rig.pairs},
      rig.time,
      rig.time};
  CHECK(late.chart()->highlightedLetter() == QStringLiteral("B"));
  rig.set.remove(b);
  CHECK(rig.chart->highlightedLetter().isEmpty());
}

// ---- The readout ----

TEST_CASE("a compared value is read with its letter and its datum",
          "[app][compare_chart]") {
  Rig rig{answer};
  rig.landed(pensacola());
  rig.landed(river());
  app::ChartSurface& panel = *rig.chart->panel();
  panel.setGeometry({.width_px = 440.0, .pane_heights_px = {140.0, 96.0}});
  panel.setActive(true);
  rig.turn();
  panel.setHover(0.0);
  rig.turn();
  const app::ReadoutListModel& readout = *panel.readout();
  const auto text = [&](int row, int role) {
    return readout.data(readout.index(row), role).toString();
  };
  using enum app::ReadoutListModel::Role;
  const auto letter = [&](int row) {
    return readout.data(readout.index(row), ColorRole)
        .value<app::ChartColor>()
        .letter();
  };
  CHECK(letter(0) == QStringLiteral("A"));
  CHECK(text(0, TextRole) == QStringLiteral("0.10 m MSL"));
  CHECK(letter(1) == QStringLiteral("B"));
}

// ---- AppState ----

TEST_CASE("AppState's compare chart follows its set", "[app][compare_chart]") {
  mov::test::app::AppStateRig rig{answer, mov::app::no_usgs_key, test_now()};
  rig.state->stationLayers()->install<Coops>(
      mov::test::app::layer_of<Coops>(mov::test::app::coops_stations()));
  rig.state->compare().set().add(pensacola());
  rig.time.advance(0ms);
  const app::Chart& chart = *rig.state->comparePanel()->chart();
  REQUIRE(mov::test::drive_until(
      [&] { return not chart.content().series().empty(); }, 30s));
  CHECK(chart.content().series()[0].label == QStringLiteral("Pensacola"));
}
