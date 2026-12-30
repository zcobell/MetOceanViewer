// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The chart's QML types (src/ui/qml_types/chart_types.hpp): QML gives a
// surface its size as a JavaScript object, and reads a frame through the
// roles, the values and the markers.

#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/view/chart_span.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/zone_offsets.hpp"

namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;

namespace {

/// 2026-12-19 00:00 UTC.
constexpr core::Time t0{
    std::chrono::sys_days{std::chrono::year{2026} / 12 / 19}};

/// A day of hourly water levels, 0 to 2.4 m, in UTC; in compare, of the
/// station in `slot`.
[[nodiscard]] app::ChartContent a_day(
    std::optional<view::CompareSlot> slot = std::nullopt) {
  core::TimeAxis times;
  std::vector<core::Sample> samples;
  for (std::int64_t i = 0; i <= 24; ++i) {
    times.push_back(t0 + (i * 1h));
    samples.push_back(core::finite_or_missing(0.1 * static_cast<double>(i)));
  }
  const auto meta =
      core::SeriesMeta::make({.quantity = core::Quantity::water_level,
                              .label = {},
                              .unit = core::LengthUnit::meter})
          .assume_datum(core::VerticalDatum::mllw);
  REQUIRE(meta.has_value());
  auto series =
      core::TimeSeries::make(std::move(times), std::move(samples), *meta);
  REQUIRE(series.has_value());
  const auto id = core::StationId<core::provider::Coops>::make("8729840");
  REQUIRE(id.has_value());
  auto shown =
      std::make_shared<const view::ShownSeries>(view::ShownSeries::make(
          *std::move(series), view::SeriesRole::observed, 0));
  const app::ChartColor color =
      slot ? app::ChartColor{*slot} : app::ChartColor{shown->color()};
  const auto span = view::samples_span(shown->series());
  auto content = app::ChartContent::make(
      {.series = {{.series = std::move(shown),
                   .owner = view::CatalogRef<core::provider::Coops>{.id = *id},
                   .color = color,
                   .label = QStringLiteral("Observed")}},
       .zone = view::ZoneOffsets::utc(),
       .span = span});
  REQUIRE(content.has_value());
  return *std::move(content);
}

}  // namespace

TEST_CASE("QML reads a chart through its registered types",
          "[ui][chart][app_types]") {
  mov::test::ManualTime time{t0 + 12h};
  app::Chart chart{time, time};
  mov::test::QuickHarness harness;
  QObject& probe = mov::test::require_loaded(harness.load(
      QStringLiteral("MetOceanViewerTests"), QStringLiteral("ChartTypesProbe"),
      {{QStringLiteral("chart"),
        QVariant::fromValue(static_cast<QObject*>(&chart))}}));
  CHECK(probe.property("surface").value<QObject*>() == chart.panel());
  CHECK(probe.property("expanded").value<QObject*>() == chart.expanded());

  REQUIRE(QMetaObject::invokeMethod(&probe, "layOut", 440.0, 140.0));
  CHECK(chart.panel()->active());
  time.advance(0ms);  // an empty chart, laid out
  chart.set_content(a_day(), app::Reset{});
  chart.panel()->setHover(0.5);
  time.advance(0ms);

  const app::Drawing drawing = mov::test::must(chart.panel()->drawing());
  CHECK(drawing.width_px == 440.0);
  CHECK(drawing.panes.front().height_px == 140.0);  // the JavaScript array

  REQUIRE(QMetaObject::invokeMethod(&probe, "readFrame"));
  CHECK(probe.property("paneText") ==
        QStringLiteral("Water level|m above MLLW|"));
  CHECK(probe.property("valueLabels").toInt() ==
        static_cast<int>(drawing.panes.front().ticks.size()));
  // The pane's delegate was made while the frame was published: its nested
  // views have each row once.
  CHECK(probe.property("nestedTicks").toInt() ==
        static_cast<int>(drawing.ticks.size()));
  CHECK(probe.property("nestedValues").toInt() ==
        static_cast<int>(drawing.panes.front().ticks.size()));
  CHECK(probe.property("nestedReadout").toInt() == 1);
  CHECK(probe.property("timeLabels")
            .toString()
            .startsWith(QStringLiteral("Dec 19|06:00|12:00|18:00")));
  CHECK(probe.property("readoutText") ==
        QStringLiteral("Observed|1.2 m|true|true"));
  CHECK(probe.property("timeText") == QStringLiteral("Dec 19, 12:00 UTC"));
  CHECK(probe.property("sampleText") ==
        QStringLiteral("00:00|Jan 28|Jan 2000"));
  CHECK(probe.property("nowShown").toBool());
  CHECK(probe.property("atFullSpan").toBool());
  CHECK(probe.property("zoneText") == QStringLiteral("UTC"));
  CHECK(probe.property("description")
            .toString()
            .startsWith(QStringLiteral("Observed from 0.0")));

  // The names that QML has for view's enumerators.
  CHECK(probe.property("linePatterns").value<QList<int>>() ==
        QList<int>{static_cast<int>(view::LinePattern::solid),
                   static_cast<int>(view::LinePattern::short_dashes),
                   static_cast<int>(view::LinePattern::long_dashes),
                   static_cast<int>(view::LinePattern::dotted)});
  CHECK(probe.property("lineStyles").value<QList<int>>() ==
        QList<int>{static_cast<int>(view::LineStyle::solid),
                   static_cast<int>(view::LineStyle::long_dashes),
                   static_cast<int>(view::LineStyle::dotted)});

  CHECK(probe.property("letterCount") == 0);
  chart.set_content(a_day(mov::test::must(view::CompareSlot::make(1))),
                    app::Reset{});
  time.advance(0ms);
  CHECK(probe.property("letterCount") == 1);
}
