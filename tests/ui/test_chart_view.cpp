// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Details panel's chart in the harness (src/ui/qml/chart/ChartView.qml;
// docs/chart-design.md §7.1): its panes and their heights, the gutter that
// they share, the axes' labels, what it says when there is nothing to draw,
// and what a screen reader hears. Where its pixels are:
// test_chart_view_pixels.cpp (label gui).

#include <QByteArray>
#include <QColor>
#include <QFont>
#include <QList>
#include <QQuickItem>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "chart_view_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/units.hpp"
#include "mov/test/design.hpp"
#include "mov/test/must.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/series_display.hpp"

namespace app = mov::app;
namespace chart = mov::test::chart;
namespace core = mov::core;
using Catch::Matchers::WithinAbs;
using mov::test::chart_view::all_shown;
using mov::test::chart_view::ChartViewRig;
using mov::test::chart_view::texts;
using mov::test::chart_view::whole_gauge;
using namespace std::chrono_literals;

namespace {

[[nodiscard]] QString text_of(const QQuickItem& item) {
  return item.property("text").toString();
}

/// The one shown item of a name.
[[nodiscard]] QQuickItem& only(ChartViewRig& rig, const char* name) {
  const auto found = rig.all(name);
  INFO(name);
  REQUIRE(found.size() == 1);
  return *found.front();
}

/// Checks the time axis as it is drawn: every label stands under its tick's
/// mark or, at an end of the plot, inside it; at most the two beside the ends
/// are left out; and no two touch. Returns how many labels show.
qsizetype check_time_labels(ChartViewRig& rig) {
  const QRectF plot = rig.plot(0);
  const auto labels = rig.all("timeLabel");
  CHECK(labels.size() >= rig.all("timeMark").size() - 2);
  double last_end = -1.0;
  for (const QQuickItem* const label : labels) {
    const QRectF at = rig.place(*label);
    const QRectF mark =
        rig.place(*mov::test::item_in(*label->parentItem(), "timeMark"));
    CAPTURE(text_of(*label).toStdString(), at.left(), at.right(),
            mark.center().x());
    const double half = at.width() / 2.0;
    CHECK_THAT(at.center().x(),
               WithinAbs(std::clamp(mark.center().x(), plot.left() + half,
                                    plot.right() - half),
                         1.0));
    CHECK(at.left() >= last_end + 4.0);
    last_end = at.right();
  }
  return labels.size();
}

/// `value` everywhere.
[[nodiscard]] chart::SampleAt constant(double value) {
  return [value](std::size_t) { return core::finite_or_missing(value); };
}

}  // namespace

TEST_CASE("One pane is 162 px high, each further one adds 130",
          "[ui][chart_view]") {
  ChartViewRig rig{chart::content_from(chart::gauge_specs())};
  CHECK(rig.view().implicitHeight() == 140.0 + 22.0);
  CHECK(rig.plot(0).top() == 0.0);
  CHECK(rig.plot(0).height() == 140.0);
  CHECK(rig.all("paneTitle").isEmpty());

  rig.chart().setVisible(chart::gauge::residual, true);
  rig.settle();
  CHECK(rig.view().implicitHeight() == 140.0 + 130.0 + 22.0);
  CHECK(rig.plot(1).top() == 140.0 + 34.0);
  CHECK(rig.plot(1).height() == 96.0);
  // The plots stand in line.
  CHECK(rig.plot(1).left() == rig.plot(0).left());
  CHECK(rig.plot(1).width() == rig.plot(0).width());
  CHECK(rig.plot(0).right() == rig.view().width());

  // Only the further pane is titled: the first one's title is the card's.
  const QRectF title = rig.place(only(rig, "paneTitle"));
  CHECK(title.left() == 0.0);
  CHECK(title.top() > rig.plot(0).bottom());
  CHECK(title.bottom() < rig.plot(1).top());
}

TEST_CASE("A pane that the card's heading does not describe has its own title",
          "[ui][chart_view]") {
  // The heading is the first series', shown or not: only the residual is left.
  ChartViewRig rig{chart::content_from(chart::gauge_specs())};
  rig.chart().setVisible(chart::gauge::residual, true);
  rig.chart().setVisible(chart::gauge::observed, false);
  rig.chart().setVisible(chart::gauge::predicted, false);
  rig.settle();
  REQUIRE(rig.all("lines").size() == 1);
  const QQuickItem& title = only(rig, "paneTitle");
  CHECK(texts(title.childItems()) == QStringList{"Residual", "m"});
  CHECK(rig.harness().accessibility_tree().contains(
      QStringLiteral("StaticText \"Residual, m\"")));
  CHECK(rig.place(title).top() >= 0.0);
  CHECK(rig.place(title).bottom() < rig.plot(0).top());
  CHECK(rig.view().implicitHeight() == 34.0 + 140.0 + 22.0);
}

TEST_CASE("The value labels end 8 px left of the plots, on their gridlines",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  double widest = 0.0;
  for (const int row : {0, 1}) {
    INFO("pane " << row);
    const QRectF plot = rig.plot(row);
    const auto labels = ChartViewRig::all(rig.pane(row), "valueLabel");
    const auto rules = ChartViewRig::all(rig.pane(row), "gridLine");
    REQUIRE(labels.size() >= 3);
    REQUIRE(rules.size() == labels.size());
    for (qsizetype i = 0; i < labels.size(); ++i) {
      const QRectF label = rig.place(*labels[i]);
      const QRectF rule = rig.place(*rules[i]);
      CAPTURE(i, text_of(*labels[i]).toStdString(), label.left(), label.top(),
              rule.top());
      CHECK(label.left() >= 0.0);
      CHECK_THAT(label.right(), WithinAbs(plot.left() - 8.0, 0.01));
      CHECK_THAT(label.center().y(), WithinAbs(rule.center().y(), 1.0));
      CHECK(rule.left() == plot.left());
      CHECK(rule.right() == plot.right());
      widest = std::max(widest, label.width());
    }
  }
  // No wider than its labels need: the zone's name is not wider here.
  widest = std::max(widest, rig.place(only(rig, "zoneLabel")).width());
  CHECK(rig.plot(0).left() == std::ceil(widest) + 8.0);
}

TEST_CASE("The zero line of a pane of differences stands out",
          "[ui][chart_view]") {
  auto specs = chart::gauge_specs();
  specs[chart::gauge::residual].sample = [](std::size_t i) {
    return core::finite_or_missing(i % 2 == 0 ? -0.1 : 0.1);
  };
  ChartViewRig rig{chart::content_from(specs)};
  rig.chart().setVisible(chart::gauge::residual, true);
  rig.settle();
  const auto labels = ChartViewRig::all(rig.pane(1), "valueLabel");
  const auto rules = ChartViewRig::all(rig.pane(1), "gridLine");
  REQUIRE(rules.size() == labels.size());
  int zeros = 0;
  for (qsizetype i = 0; i < rules.size(); ++i) {
    const bool zero = text_of(*labels[i]) == QStringLiteral("0.0");
    zeros += zero ? 1 : 0;
    INFO(text_of(*labels[i]).toStdString());
    CHECK(
        rules[i]->property("color").value<QColor>() ==
        mov::test::token_color(rig.harness(), zero ? "axisLine" : "gridLine"));
  }
  CHECK(zeros == 1);
}

TEST_CASE("The gutter only grows while zoomed, and starts anew after",
          "[ui][chart_view]") {
  // 0 to 1 m but for one hour at a thousand.
  auto spec = chart::gauge_specs()[0];
  spec.sample = [](std::size_t i) {
    return core::finite_or_missing(
        i / 10 == 36 ? 1000.0 + (static_cast<double>(i % 10) / 100.0)
                     : static_cast<double>(i % 100) / 100.0);
  };
  ChartViewRig rig{chart::content_from({spec})};
  const double whole = rig.plot(0).left();
  // Its first day, without that hour: labels such as 0.25.
  rig.chart().zoomAt(0.0, 0.1);
  rig.settle();
  const double day = rig.plot(0).left();
  CHECK(day >= whole);
  // That hour: 1,000.02.
  rig.chart().resetZoom();
  rig.settle();
  rig.chart().zoomAt(365.0 / 720.0, 0.01);
  rig.settle();
  const double hour = rig.plot(0).left();
  CHECK(hour > whole);
  // Panned away from it, the plots stay where they are.
  rig.chart().panBy(-10.0);
  rig.settle();
  CHECK(rig.plot(0).left() == hour);
  rig.chart().resetZoom();
  rig.settle();
  CHECK(rig.plot(0).left() == whole);

  // Other data over a zoomed window start anew too.
  rig.chart().zoomAt(365.0 / 720.0, 0.01);
  rig.settle();
  REQUIRE(rig.plot(0).left() == hour);
  const app::ChartState state = mov::test::must(rig.chart().state());
  rig.chart().set_content(chart::content_from({chart::gauge_specs()[0]}),
                          app::Restore{.state = state});
  rig.settle();
  CHECK(rig.plot(0).left() < hour);
}

TEST_CASE("High contrast's longer dashes need more room", "[ui][chart_view]") {
  // 280 hours: some 9.7 px a stroke, over 7.5 px and under 12.5.
  constexpr std::size_t days = 40;
  ChartViewRig rig{chart::content_from({chart::hourly_tide(days)})};
  rig.chart().zoomAt(0.5, 280.0 / (24.0 * days));
  rig.settle();
  const auto dashed = [&rig] {
    return mov::test::must(rig.surface().drawing()).series.front().pattern ==
           mov::view::LinePattern::short_dashes;
  };
  CHECK(dashed());
  rig.set_token("highContrast", true);
  rig.settle();
  CHECK_FALSE(dashed());
}

TEST_CASE("The time axis names the days in semibold, inside the plot",
          "[ui][chart_view]") {
  ChartViewRig rig{chart::content_from(chart::gauge_specs())};
  const QRectF plot = rig.plot(0);
  const auto labels = rig.all("timeLabel");
  // Three days from midnight in Chicago.
  const QStringList named = texts(labels);
  INFO(named.join(u'|').toStdString());
  for (const char* const day : {"Dec 19", "Dec 20", "Dec 21"}) {
    CHECK(named.contains(QString::fromLatin1(day)));
  }
  CHECK(text_of(only(rig, "zoneLabel")) == QStringLiteral("CST"));
  double last_end = plot.left() - 8.0;
  for (const QQuickItem* const label : labels) {
    const QRectF at = rig.place(*label);
    CAPTURE(text_of(*label).toStdString(), at.left(), at.right());
    CHECK(at.left() >= plot.left());
    CHECK(at.right() <= plot.right() + 0.51);  // whole px
    CHECK(at.left() >= last_end + 8.0 - 0.51);
    CHECK(at.top() >= plot.bottom());
    CHECK(at.bottom() <= rig.view().implicitHeight());
    last_end = at.right();
    const bool is_day = text_of(*label).startsWith(QStringLiteral("Dec"));
    CHECK((label->property("font").value<QFont>().weight() ==
           QFont::DemiBold) == is_day);
  }
  // The zone's name stands in the gutter, on the labels' line.
  const QRectF zone = rig.place(only(rig, "zoneLabel"));
  CHECK(zone.right() <= plot.left());
  CHECK_THAT(zone.bottom(),
             WithinAbs(rig.place(*labels.front()).bottom(), 1.0));
}

TEST_CASE("A date at the plot's end stays, and the hour beside it goes",
          "[ui][chart_view]") {
  // From 01:00 to midnight, an hour named every three: the date, moved inside
  // the plot, needs 21:00's place.
  chart::SeriesSpec spec = chart::gauge_specs()[0];
  spec.begin = chart::t0 + 1h;
  spec.count = 231;
  ChartViewRig rig{chart::content_from({spec})};
  const QStringList named = texts(rig.all("timeLabel"));
  CAPTURE(named.join(u'|').toStdString());
  CHECK(named == QStringList{QStringLiteral("03:00"), QStringLiteral("06:00"),
                             QStringLiteral("09:00"), QStringLiteral("12:00"),
                             QStringLiteral("15:00"), QStringLiteral("18:00"),
                             QStringLiteral("Dec 20")});
}

TEST_CASE("One zone's name is never cut off", "[ui][chart_view]") {
  // Offsets in minutes are names as wide as any, and "AEST/AEDT" the widest
  // of a common pair. Where a zone has no name, its two offsets are told: in
  // Santiago everywhere, on Windows and macOS in Sydney too, whose names they
  // know in Australian English only.
#if defined(Q_OS_WIN) or defined(Q_OS_MACOS)
  constexpr const char* sydney = "UTC+11/+10";
#else
  constexpr const char* sydney = "AEDT/AEST";
#endif
  const core::Time new_year{
      std::chrono::sys_days{std::chrono::year{2026} / 1 / 1}};
  const core::Time sydney_change{
      std::chrono::sys_days{std::chrono::year{2026} / 4 / 4} + 16h};
  const core::Time anchorage_change{
      std::chrono::sys_days{std::chrono::year{2026} / 3 / 8} + 11h};
  const core::Time santiago_change{
      std::chrono::sys_days{std::chrono::year{2026} / 4 / 5} + 3h};
  const core::Time lord_howe_change{
      std::chrono::sys_days{std::chrono::year{2026} / 4 / 4} + 15h};
  struct Case {
    const char* zone = nullptr;
    core::Time begin;
    const char* name = nullptr;
  };
  for (const Case& c :
       {Case{.zone = "America/Sao_Paulo",
             .begin = new_year,
             .name = "UTC\u221203:00"},
        Case{.zone = "Asia/Colombo", .begin = new_year, .name = "UTC+05:30"},
        Case{.zone = "Asia/Kathmandu", .begin = new_year, .name = "UTC+05:45"},
        Case{.zone = "America/Anchorage",
             .begin = anchorage_change - 36h,
             .name = "AKST/AKDT"},
        Case{.zone = "Australia/Sydney",
             .begin = sydney_change - 36h,
             .name = sydney},
        Case{.zone = "America/Santiago",
             .begin = santiago_change - 36h,
             .name = "UTC\u221203/\u221204"},
        Case{.zone = "Australia/Lord_Howe",
             .begin = lord_howe_change - 36h,
             .name = "UTC+11:00/+10:30"}}) {
    INFO(c.zone);
    std::vector<app::ChartSeries> series;
    series.push_back(
        chart::chart_series({.begin = c.begin}, chart::station("8729840")));
    ChartViewRig rig{chart::content_of(std::move(series), std::nullopt,
                                       QTimeZone{QByteArray{c.zone}})};
    const QQuickItem& zone = only(rig, "zoneLabel");
    CHECK(text_of(zone).toStdString() == c.name);
    CHECK_FALSE(zone.property("truncated").toBool());
    CHECK(rig.place(zone).right() <= rig.plot(0).left());
  }
}

TEST_CASE("The time labels stand under their ticks and do not touch",
          "[ui][chart_view]") {
  ChartViewRig rig{chart::content_from(chart::gauge_specs())};
  for (int step = 0; step < 30; ++step) {
    INFO("step " << step << ": "
                 << texts(rig.all("timeLabel")).join(u'|').toStdString());
    CHECK(check_time_labels(rig) >= 1);
    rig.chart().zoomAt(0.4, 0.85);
    rig.settle();
  }
}

TEST_CASE("Three days are labelled every twelve hours, as drawn",
          "[ui][chart_view]") {
  ChartViewRig rig{chart::content_from(chart::gauge_specs())};
  CHECK(texts(rig.all("timeLabel")).filter(QStringLiteral("12:00")).size() ==
        3);
}

TEST_CASE("Time labels keep apart over a clock change", "[ui][chart_view]") {
  // Clocks go back at 07:00 UTC on 1 November 2026: the hour's two passes
  // are named "01:00 CDT" and "01:00 CST", far wider than "00:00".
  const core::Time change{
      std::chrono::sys_days{std::chrono::year{2026} / 11 / 1} + 7h};
  ChartViewRig rig{chart::content_from({{.begin = change - 36h}})};
  bool zone_named = false;
  for (int step = 0; step < 24; ++step) {
    const QStringList named = texts(rig.all("timeLabel"));
    INFO("step " << step << ": " << named.join(u'|').toStdString());
    CHECK(check_time_labels(rig) >= 1);
    zone_named =
        zone_named or not named.filter(QStringLiteral("CST")).isEmpty();
    rig.chart().zoomAt(0.5, 0.85);
    rig.settle();
  }
  CHECK(zone_named);
}

TEST_CASE("Time labels keep apart in a repeated hour of one zone name",
          "[ui][chart_view]") {
  // The content begins after the clocks went back, in the hour's second pass:
  // the zone has one name in all of it, and still "01:15 CST" is as wide as in
  // a window over the change. Moscow kept its one name over the change of
  // October 2014, so there the times name their offset, "01:15 UTC+03:00".
  // Windows and macOS have no "MSK", so there the axis names it too.
#if defined(Q_OS_WIN) or defined(Q_OS_MACOS)
  constexpr const char* moscow = "UTC+03:00";
#else
  constexpr const char* moscow = "MSK";
#endif
  struct Case {
    const char* zone = nullptr;
    core::Time change;
    const char* axis_name = nullptr;
    const char* time_name = nullptr;
  };
  for (const Case& c :
       {Case{.zone = "America/Chicago",
             .change =
                 std::chrono::sys_days{std::chrono::year{2026} / 11 / 1} + 7h,
             .axis_name = "CST",
             .time_name = "CST"},
        Case{.zone = "Europe/Moscow",
             .change =
                 std::chrono::sys_days{std::chrono::year{2014} / 10 / 25} + 22h,
             .axis_name = moscow,
             .time_name = "UTC+03:00"}}) {
    INFO(c.zone);
    std::vector<app::ChartSeries> series;
    series.push_back(chart::chart_series(
        {.begin = c.change + 6min, .step = 1min, .count = 180},
        chart::station("8729840")));
    ChartViewRig rig{chart::content_of(std::move(series), std::nullopt,
                                       QTimeZone{QByteArray{c.zone}})};
    CHECK(text_of(only(rig, "zoneLabel")) == QLatin1String{c.axis_name});
    int named = 0;
    for (int step = 0; step < 12; ++step) {
      const QStringList texts_now = texts(rig.all("timeLabel"));
      INFO("step " << step << ": " << texts_now.join(u'|').toStdString());
      check_time_labels(rig);
      named +=
          static_cast<int>(texts_now.filter(QLatin1String{c.time_name}).size());
      rig.chart().zoomAt(0.1, 0.8);
      rig.settle();
    }
    CHECK(named >= 2);
  }
}

TEST_CASE("View and surface settle: a frame, and one for another gutter",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  CHECK(rig.turn() == 0);
  rig.chart().set_content(chart::content_from(chart::gauge_specs()),
                          app::Reset{});
  CHECK(rig.settle() <= 2);

  // A pan step whose labels need no wider gutter is one frame.
  rig.chart().zoomAt(0.5, 0.4);
  rig.settle();
  const double gutter = rig.plot(0).left();
  for (int step = 0; step < 8; ++step) {
    INFO("pan step " << step);
    rig.chart().panBy(step < 4 ? 0.1 : -0.1);
    CHECK(rig.turn() == 1);
    CHECK(rig.turn() == 0);
  }
  CHECK(rig.plot(0).left() == gutter);
}

TEST_CASE("The plots show once they stand where they stay",
          "[ui][chart_view]") {
  // The first frame has no gutter yet. It asks for the second in the same
  // turn of the clock.
  mov::test::ManualTime time{chart::t0 + 72h};
  app::Chart shown{time, time};
  shown.set_content(chart::content_from(chart::gauge_specs()), app::Reset{});
  mov::test::QuickHarness harness;
  static_cast<void>(mov::test::require_loaded(harness.load_source(
      mov::test::chart_view::card,
      {{QStringLiteral("chart"),
        QVariant::fromValue(static_cast<QObject*>(&shown))}})));
  REQUIRE(harness.expose());
  const auto opacity = [&] {
    double all = 1.0;
    for (const QQuickItem* item = mov::test::item_named(harness, "lines");
         item != nullptr; item = item->parentItem()) {
      all *= item->opacity();
    }
    return all;
  };
  std::vector<double> frames;
  const auto watch =
      QObject::connect(shown.panel(), &app::ChartSurface::drawingChanged,
                       shown.panel(), [&] { frames.push_back(opacity()); });
  time.advance(0ms);
  QObject::disconnect(watch);
  CHECK(frames == std::vector{0.0, 1.0});
}

TEST_CASE("A long pane title is cut off before its unit", "[ui][chart_view]") {
  auto specs = chart::gauge_specs();
  specs.resize(1);
  specs.push_back(
      {.role = mov::view::SeriesRole::other,
       .quantity = mov::test::must(core::GenericQuantity::parse(
           {.token = "usgs_63680", .standard_name = ""})),
       .label = "Turbidity, water, unfiltered, monochrome near infra-red LED "
                "light, 780-900 nm, detection angle 90 +-2.5 degrees",
       .unit = core::SpeedUnit::meter_per_second});
  ChartViewRig rig{all_shown(specs)};
  const QQuickItem& title = only(rig, "paneTitle");
  const auto parts = title.childItems();
  REQUIRE(parts.size() == 2);
  CHECK(parts[0]->property("truncated").toBool());
  CHECK(text_of(*parts[1]) == QStringLiteral("m/s"));
  CHECK_FALSE(parts[1]->property("truncated").toBool());
  CHECK(rig.place(*parts[1]).left() >= rig.place(*parts[0]).right());
  CHECK(rig.place(*parts[1]).right() <= rig.view().width());
}

TEST_CASE("The surface draws only while its view shows", "[ui][chart_view]") {
  ChartViewRig rig{chart::content_from(chart::gauge_specs())};
  CHECK(rig.surface().active());
  rig.view().setVisible(false);
  CHECK_FALSE(rig.surface().active());
  rig.view().setVisible(true);
  CHECK(rig.surface().active());
}

TEST_CASE("The surface stops drawing when its view goes", "[ui][chart_view]") {
  const mov::test::ManualTime time{chart::t0 + 72h};
  mov::test::ManualTime timers{chart::t0 + 72h};
  app::Chart shown{time, timers};
  shown.set_content(chart::content_from(chart::gauge_specs()), app::Reset{});
  {
    mov::test::QuickHarness harness;
    static_cast<void>(mov::test::require_loaded(harness.load_source(
        mov::test::chart_view::card,
        {{QStringLiteral("chart"),
          QVariant::fromValue(static_cast<QObject*>(&shown))}})));
    REQUIRE(harness.show());
    CHECK(shown.panel()->active());
  }
  CHECK_FALSE(shown.panel()->active());
}

TEST_CASE("With every series hidden the chart says so and keeps its height",
          "[ui][chart_view]") {
  ChartViewRig rig{chart::content_from(chart::gauge_specs())};
  CHECK(rig.all("chartNothingShown").isEmpty());
  rig.chart().setVisible(chart::gauge::observed, false);
  rig.chart().setVisible(chart::gauge::predicted, false);
  rig.settle();
  CHECK(text_of(only(rig, "chartNothingShown")) ==
        QStringLiteral("Every series is hidden"));
  CHECK(rig.view().implicitHeight() == 140.0 + 22.0);
}

TEST_CASE("A pane without observations yet says so", "[ui][chart_view]") {
  // The window lies after now, and the provider sent empty rows for it.
  auto specs = chart::gauge_specs();
  specs[chart::gauge::observed].sample = chart::all_missing();
  specs.erase(specs.begin() + chart::gauge::predicted);
  ChartViewRig rig{
      chart::content_from(specs, chart::range(chart::t0, chart::t0 + 72h)),
      chart::t0 - 1h};
  CHECK(text_of(only(rig, "paneEmptyText")) ==
        QStringLiteral("No observations yet"));
  const QRectF said = rig.place(only(rig, "paneEmptyText"));
  CHECK_THAT(said.center().x(), WithinAbs(rig.plot(0).center().x(), 0.51));
  CHECK_THAT(said.center().y(), WithinAbs(rig.plot(0).center().y(), 0.51));
}

TEST_CASE("A pane without values says so", "[ui][chart_view]") {
  auto spec = chart::gauge_specs()[chart::gauge::observed];
  spec.sample = chart::all_missing();
  ChartViewRig rig{chart::content_from({spec})};
  CHECK(text_of(only(rig, "paneEmptyText")) ==
        QStringLiteral("No values in this range"));
}

TEST_CASE("Panes past the third are named under the chart",
          "[ui][chart_view]") {
  std::vector<chart::SeriesSpec> specs;
  for (const auto& [quantity, unit] :
       {std::pair{core::Quantity::water_level,
                  core::Unit{core::LengthUnit::meter}},
        std::pair{core::Quantity::air_temperature,
                  core::Unit{core::TemperatureUnit::celsius}},
        std::pair{core::Quantity::air_pressure,
                  core::Unit{core::PressureUnit::hectopascal}},
        std::pair{core::Quantity::wind_speed,
                  core::Unit{core::SpeedUnit::meter_per_second}}}) {
    specs.push_back(
        {.role = specs.empty() ? mov::view::SeriesRole::observed
                               : mov::view::SeriesRole::other,
         .quantity = quantity,
         .sample = constant(1.0 + static_cast<double>(specs.size())),
         .other_index = specs.empty() ? 0 : specs.size() - 1,
         .unit = unit});
  }
  ChartViewRig rig{all_shown(specs)};
  // The view gives the surface a height for as many panes as it draws.
  CHECK(std::cmp_equal(rig.view()
                           .property("room")
                           .value<app::SurfaceGeometry>()
                           .pane_heights_px.size(),
                       app::ChartSurface::max_panel_panes));
  CHECK(rig.plot(2).height() == 96.0);
  REQUIRE(rig.surface().omittedPanes().size() == 1);
  CHECK(rig.all("lines").size() == 3);
  const QQuickItem& said = only(rig, "omittedPanes");
  CHECK(text_of(said) == QStringLiteral("Not shown here: ") +
                             rig.surface().omittedPanes().front());
  CHECK(rig.place(said).top() >= rig.place(only(rig, "zoneLabel")).bottom());
}

TEST_CASE("A screen reader hears one chart, its panes' titles and no ticks",
          "[ui][chart_view]") {
  ChartViewRig rig{whole_gauge()};
  const QString tree = rig.harness().accessibility_tree();
  INFO(tree.toStdString());
  CHECK(
      tree.contains(QStringLiteral("  Chart \"Water level chart, Pensacola\"\n"
                                   "    StaticText \"Residual, m\"\n")));
  CHECK_FALSE(tree.contains(QStringLiteral("Dec 20")));
  CHECK_FALSE(tree.contains(QStringLiteral("CST")));
  CHECK_FALSE(rig.chart().description().isEmpty());
  CHECK(mov::test::accessible_description(rig.view()) ==
        rig.chart().description());
}
