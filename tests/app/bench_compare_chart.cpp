// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What a compared station's landing costs on the GUI thread
// (docs/chart-design.md §6.3): six gauges with a year of 6-minute pairs, from
// answers made here, through CompareData and CompareChartFeed to the frame
// after. Hidden; by name:
//   mov_app_tests "[benchmark][compare_chart]"

#include <QByteArray>
#include <QDateTime>
#include <QObject>
#include <QString>
#include <QTimeZone>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <format>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "catalog_test_support.hpp"
#include "compare_data_rig.hpp"
#include "details_rig.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/app/compare_chart_feed.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/compare_undo.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/zone_offsets.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/compare.hpp"

namespace {

using mov::test::app::Coops;
using mov::test::app::ref;
using mov::test::app::test_now;
using mov::test::providers::FakeResponse;
using mov::test::providers::HttpRequest;
namespace app = mov::app;
namespace core = mov::core;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

constexpr int gauges = 6;

[[nodiscard]] std::string id_of(int gauge) {
  return std::to_string(8'700'001 + gauge);
}

/// Every six minutes of what is asked, tides of the gauge's own height.
[[nodiscard]] FakeResponse six_minutes(const HttpRequest& r) {
  const QUrlQuery query{r.url};
  const auto time_of = [&query](const QString& name) {
    QDateTime t =
        QDateTime::fromString(query.queryItemValue(name, QUrl::FullyDecoded),
                              QStringLiteral("yyyyMMdd HH:mm"));
    t.setTimeZone(QTimeZone::utc());
    return std::chrono::sys_time<std::chrono::minutes>{
        std::chrono::minutes{t.toSecsSinceEpoch() / 60}};
  };
  const bool predictions = query.queryItemValue(QStringLiteral("product")) ==
                           QStringLiteral("predictions");
  const std::string station =
      query.queryItemValue(QStringLiteral("station")).toStdString();
  const double height = 0.5 + (0.1 * static_cast<double>(station.back() - '0'));
  std::string body =
      predictions
          ? R"({"predictions":[)"
          : std::format(R"({{"metadata":{{"id":"{}"}},"data":[)", station);
  const auto begin = time_of(QStringLiteral("begin_date"));
  const auto end = time_of(QStringLiteral("end_date"));
  for (auto t = begin; t <= end; t += 6min) {
    const double hours = static_cast<double>(t.time_since_epoch().count()) / 60;
    const double level = (height * std::sin(hours / 1.977)) +
                         (predictions ? 0.0 : 0.05 * std::sin(hours * 7.0));
    body += std::format(R"({}{{"t":"{:%Y-%m-%d %H:%M}","v":"{:.3f}"{}}})",
                        t == begin ? "" : ",", t, level,
                        predictions ? "" : R"(,"s":"0","f":"0,0,0,0","q":"v")");
  }
  return mov::test::providers::json(QByteArray::fromStdString(body + "]}"));
}

[[nodiscard]] double ms(std::chrono::nanoseconds t) {
  return std::chrono::duration<double, std::milli>(t).count();
}

template <class Work>
[[nodiscard]] double timed(Work work) {
  const auto start = Clock::now();
  work();
  return ms(Clock::now() - start);
}

/// The room of the panel's chart, and of the expanded one's in a window of
/// 1440 by 900, on a screen of two device pixels a pixel.
[[nodiscard]] app::SurfaceGeometry geometry(double width_px,
                                            double overview_px) {
  return {.width_px = width_px,
          .device_pixel_ratio = 2.0,
          .pane_heights_px = {140.0, 96.0, 96.0, 96.0, 96.0, 96.0},
          .time_labels = {.time_px = 60.0, .day_px = 60.0, .month_px = 60.0},
          .min_value_spacing_px = 24.0,
          .zoom_pill_px = 34.0,
          .now_label_px = 16.0,
          .overview_width_px = overview_px};
}

}  // namespace

TEST_CASE("six gauges with a year of 6-minute values land on the chart",
          "[.][benchmark][compare_chart]") {
  mov::test::app::CompareDataRig rig{six_minutes};
  std::string catalog;
  for (int i = 0; i < gauges; ++i) {
    catalog += std::format(
        R"({}{{"id":"{}","name":"Gauge {}","lon":-87,"lat":30,"coops":{{"observed":["six_minute"],"predictions":"any_interval","datums_offered":["MLLW"],"datums":{{"MLLW":-0.2}}}}}})",
        i == 0 ? "" : ",\n", id_of(i), i);
  }
  rig.layers.install<Coops>(
      mov::test::app::layer_of<Coops>(mov::test::app::catalog_of<Coops>(
          mov::test::app::catalog_text("noaa_coops", catalog))));
  rig.set_zone("America/Chicago");

  // Around the feed's own slot, which is connected between these two.
  Clock::time_point heard;
  std::vector<double> landings;
  QObject::connect(rig.compare.get(), &app::CompareData::stateChanged,
                   &rig.context, [&] { heard = Clock::now(); });
  const app::StationSources stations{.catalogs = rig.layers,
                                     .projects = rig.projects};
  app::CompareChartFeed feed{{.set = rig.set,
                              .data = *rig.compare,
                              .display = rig.display,
                              .stations = stations,
                              .pairs = rig.pairs},
                             rig.time,
                             rig.time};
  app::ChartSurface& panel = *feed.chart()->panel();
  panel.setGeometry(geometry(416.0, 0.0));
  panel.setActive(true);
  std::size_t lines = 0;
  std::vector<double> frames;
  QObject::connect(
      rig.compare.get(), &app::CompareData::stateChanged, &rig.context, [&] {
        const std::size_t now = feed.chart()->content().series().size();
        if (std::exchange(lines, now) != now) {
          landings.push_back(ms(Clock::now() - heard));
        }
      });

  for (int i = 0; i < gauges; ++i) {
    rig.set.add(ref<Coops>(id_of(i)));
  }
  rig.turn();
  rig.compare->set_range(core::Between{
      mov::test::providers::span(test_now() - (24h * 366), test_now() - 24h)});
  rig.time.advance(app::CompareData::range_settle);
  const auto cost_of = [](app::ChartSurface& surface) {
    const app::SurfaceCosts c = surface.take_costs();
    return std::pair{ms(c.drawing + c.readout + c.publishing), ms(c.overview)};
  };
  std::size_t drawn = 0;
  REQUIRE(mov::test::drive_until(
      [&] {
        if (std::exchange(drawn, lines) != lines) {
          std::ignore = panel.take_costs();
          rig.turn();
          frames.push_back(cost_of(panel).first);
        } else {
          rig.turn();
        }
        return lines == gauges;
      },
      600s));
  const auto series = feed.chart()->content().series();
  REQUIRE(series.size() == gauges);
  CHECK(series[0].series->series().times().size() > 87'000);
  for (const double ms : landings) {
    WARN(std::format("a landing, in order: {:.3f} ms", ms));
  }
  for (const double ms : frames) {
    WARN(std::format("a panel's frame after a landing: {:.2f} ms", ms));
  }

  app::ChartSurface& expanded = *feed.chart()->expanded();
  expanded.setGeometry(geometry(1080.0, 1080.0));
  expanded.setStacked(true);
  expanded.setActive(true);
  rig.turn();
  const auto [frame, overview] = cost_of(expanded);
  WARN(std::format("expanded, six panes: {:.2f} ms, its overview {:.2f} ms",
                   frame, overview));
  app::CompareUndo undo{rig.set, *rig.compare, stations};
  const app::ComparePanel rows{{.set = rig.set,
                                .data = *rig.compare,
                                .undo = undo,
                                .feed = feed,
                                .selection = rig.selection,
                                .query = rig.query,
                                .display = rig.display,
                                .stations = stations,
                                .clock = rig.time}};
  const auto read_all = [&rows] {
    for (const int role : rows.roleNames().keys()) {
      for (int row = 0; row < rows.count(); ++row) {
        std::ignore = rows.data(rows.index(row), role);
      }
    }
  };
  WARN(std::format("every text of six rows: {:.2f} ms", timed(read_all)));
  rig.set.highlight(mov::test::must(rig.set.members()[0]).id);
  WARN(std::format("the same, one of them highlighted: {:.2f} ms",
                   timed(read_all)));
  WARN(std::format("another measure: {:.3f} ms", timed([&] {
                     feed.set_measure(mov::view::SeriesMeasure::residual);
                   })));
  const auto span = mov::test::must(feed.chart()->content().span());
  for (const QTimeZone& zone : {QTimeZone{QByteArrayLiteral("America/Chicago")},
                                QTimeZone{QTimeZone::LocalTime}}) {
    std::vector<double> made;
    made.reserve(21);
    for (int i = 0; i < 21; ++i) {
      made.push_back(
          timed([&] { std::ignore = app::zone_offsets(zone, span); }));
    }
    WARN(std::format("a zone table: first {:.3f} ms, median {:.3f} ms",
                     made.front(), (std::ranges::sort(made), made[10])));
  }
}
