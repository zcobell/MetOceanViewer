// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What stands on an exported image (mov/app/image_page.hpp;
// docs/chart-design.md §6.4): the station, its source, the window in the zone
// shown, who made it and when, and the chart as it is.

#include <QCoreApplication>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <vector>

#include "chart_test_support.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/app/image_page.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/station.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"

namespace app = mov::app;
namespace core = mov::core;
using namespace mov::test::chart;

using mov::test::must;

namespace {

[[nodiscard]] app::StationFacts pensacola() {
  return {.name = QStringLiteral("Pensacola"),
          .id = QStringLiteral("8729840"),
          .source = app::CatalogSource{core::DataSource::noaa_coops},
          .token = QStringLiteral("noaa_coops"),
          .label = QStringLiteral("NOAA CO-OPS"),
          .type = QStringLiteral("Water level"),
          .at = std::nullopt};
}

[[nodiscard]] app::ImagePage page() {
  return {.size = QSizeF{1920.0, 1080.0},
          .max_height = 2000.0,
          .dpi = 192.0,
          .line_widths = {.observed = 3.0, .other = 2.5},
          .text_size = [](const QString&,
                          app::PictureFont) { return QSizeF{10.0, 10.0}; },
          .paint = {},
          .paint_on = app::PaintThread::pool};
}

struct ChartRig {
  ChartRig() { chart.set_content(content_from(gauge_specs()), app::Reset{}); }
  mov::test::ManualTime time{t0};
  app::Chart chart{time, time};
};

}  // namespace

TEST_CASE("an image says what it is of, when, and what made it",
          "[app][chart][image]") {
  const ChartRig rig;
  const core::Time made = t0 + (24h * 6) + 3h + 12min;
  const auto in =
      app::picture_inputs(rig.chart, must(rig.chart.viewport()),
                          app::station_words(pensacola()), page(), made);
  CHECK(in.title == QStringLiteral("Pensacola"));
  // The zone is the chart's; the days are the window's.
  CHECK(in.title_lines ==
        QStringList{QStringLiteral("NOAA CO-OPS · 8729840"),
                    QStringLiteral("Dec 19, 2026, 00:00 CST to Dec 22, 2026, "
                                   "00:00 CST")});
  CHECK(in.footer ==
        QStringLiteral("MetOceanViewer %1 · made Dec 25, 2026, 09:12 UTC")
            .arg(QCoreApplication::applicationVersion()));
  CHECK(in.now == made);
}

TEST_CASE("an image is of the chart as it is", "[app][chart][image]") {
  ChartRig rig;
  rig.chart.setVisible(gauge::predicted, false);
  rig.chart.setVisible(gauge::residual, true);
  rig.chart.zoomAt(0.5, 0.5);
  CHECK(app::picture_panes(rig.chart) == 2);
  const auto in =
      app::picture_inputs(rig.chart, must(rig.chart.viewport()),
                          app::station_words(pensacola()), page(), t0);
  CHECK(in.visible == std::vector<bool>{true, false, true});
  CHECK(in.viewport == must(rig.chart.viewport()));
  REQUIRE(in.content.series().size() == 3);
  CHECK(in.content.series()[0].series ==
        rig.chart.content().series()[0].series);
  CHECK(in.title_lines[1].startsWith(QStringLiteral("Dec 19, 2026, 18:00")));
  // The page's.
  CHECK(in.size == QSizeF{1920.0, 1080.0});
  CHECK(in.max_height == 2000.0);
  CHECK(in.dpi == 192.0);
  CHECK(in.line_widths == mov::view::LineWidths{.observed = 3.0, .other = 2.5});
}

TEST_CASE("an image's texts from outside are printable",
          "[app][chart][image]") {
  const ChartRig rig;
  app::StationFacts station = pensacola();
  station.name = QStringLiteral("a\u202eb\nc");
  station.id = station.name;
  station.label = QStringLiteral("x\ty.nc");
  const auto in = app::picture_inputs(rig.chart, must(rig.chart.viewport()),
                                      app::station_words(station), page(), t0);
  CHECK(in.title == QStringLiteral("a\\u{202E}b\\x0Ac"));
  // Named by its id, which is not said twice.
  CHECK(in.title_lines.front() == QStringLiteral("x\\x09y.nc"));
}
