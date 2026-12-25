// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// ChartContent (mov/app/chart_content.hpp; docs/chart-design.md §5.5, §6.1).

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "chart_test_support.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/zone_offsets.hpp"
#include "mov/view/zone_offsets.hpp"

namespace app = mov::app;
namespace view = mov::view;
using namespace mov::test::chart;

TEST_CASE("the default content is empty", "[app][chart][chart_content]") {
  const app::ChartContent none;
  CHECK(none.series().empty());
  CHECK_FALSE(none.span());
  CHECK(none.panes(app::PaneLayout::overlay).empty());
  CHECK(none.panes(app::PaneLayout::stacked).empty());
  CHECK_FALSE(none.smallest_step());
}

TEST_CASE("content refuses a zone that does not cover its span",
          "[app][chart][chart_content]") {
  const auto make = [](mov::core::TimeRange zone_span) {
    std::vector<app::ChartSeries> series{
        chart_series({.count = 241}, station("8729840"))};
    return app::ChartContent::make(
        {.series = std::move(series),
         .zone = app::zone_offsets(chicago(), zone_span),
         .span = range(t0, t0 + 24h)});
  };
  // The table reaches a day past what it is made for.
  CHECK(make(range(t0, t0 + 24h)).has_value());
  const auto late = make(range(t0 + 25h, t0 + 30h));
  REQUIRE_FALSE(late.has_value());
  CHECK(late.error() == app::ZoneDoesNotCover{.span = range(t0, t0 + 24h)});
  CHECK_FALSE(make(range(t0 - 30h, t0 - 5h)).has_value());
}

TEST_CASE("content spans its request and its samples",
          "[app][chart][chart_content]") {
  const auto content =
      content_from({{.count = 11}}, range(t0 - 1h, t0 + 30min));
  CHECK(content.span() == range(t0 - 1h, t0 + 1h + 1ms));
  // Nothing requested and no sample: series, and nothing to draw.
  const auto empty = content_from({{.count = 0}});
  CHECK(empty.series().size() == 1);
  CHECK_FALSE(empty.span());
}

TEST_CASE("content can span less than its samples",
          "[app][chart][chart_content]") {
  const auto content =
      app::content_in_zone({chart_series({.count = 241}, station("8729840"))},
                           chicago(), range(t0 + 5h, t0 + 6h));
  CHECK(content.span() == range(t0 + 5h, t0 + 6h));
  // The table knows a day more at each end.
  CHECK(content.zone().covers().contains(range(t0 + 5h - 24h, t0 + 6h + 24h)));
}

TEST_CASE("content groups its series into panes",
          "[app][chart][chart_content]") {
  const auto series_of = [](const app::ChartContent& content,
                            app::PaneLayout layout) {
    std::vector<std::vector<std::size_t>> out;
    for (const view::AxisGroup& pane : content.panes(layout)) {
      out.push_back(pane.series);
    }
    return out;
  };
  using Panes = std::vector<std::vector<std::size_t>>;
  CHECK(series_of(content_from(gauge_specs()), app::PaneLayout::overlay) ==
        Panes{{0, 1}, {2}});

  const std::vector<app::ChartSeries> two{
      chart_series(gauge_specs()[0], station("8729840")),
      chart_series(gauge_specs()[0], station("8735180"))};
  CHECK(series_of(content_of(two), app::PaneLayout::overlay) == Panes{{0, 1}});
  CHECK(series_of(content_of(two), app::PaneLayout::stacked) ==
        Panes{{0}, {1}});
}

TEST_CASE("the smallest step counts every series, hidden ones too",
          "[app][chart][chart_content]") {
  const auto content =
      content_from({{.step = 1h, .count = 24},
                    {.role = view::SeriesRole::residual,
                     .quantity = mov::core::Quantity::difference,
                     .step = 6min,
                     .count = 240},
                    {.count = 1}});
  CHECK(content.smallest_step() == mov::core::Time::duration{6min});
}
