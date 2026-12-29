// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// view::summarize of high-water marks (mov/view/mark_content.hpp).

#include <catch2/catch_test_macros.hpp>
#include <optional>

#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
#include "mov/view/mark_content.hpp"
#include "mov/view/project_summary.hpp"

namespace core = mov::core;
namespace view = mov::view;

namespace {

core::HighWaterMark mark(double lat, double lon, core::WetDry modeled) {
  const auto meters = [](double m) {
    return core::Length::in(m, core::LengthUnit::meter);
  };
  return {.location = core::Location::make({.lat = lat, .lon = lon}).value(),
          .ground = meters(0.5),
          .observed = meters(2),
          .modeled = modeled};
}

}  // namespace

TEST_CASE("a file of marks is told by their number, the dry ones and the box",
          "[view][marks]") {
  const core::Wet wet{.elevation =
                          core::Length::in(2, core::LengthUnit::meter)};
  const view::MarkContent content{
      .file = "gustav.csv",
      .marks = {mark(30, -88, wet), mark(29, -87, core::Dry{}),
                mark(29.5, -89, wet)},
      .unit = core::MarkUnit::foot};
  const view::MarkSummary summary = view::summarize(content);
  CHECK(summary.marks == 3);
  CHECK(summary.dry == 1);
  const view::GeoBounds box = mov::test::must(summary.bounds);
  CHECK(box.south_west.lat() == 29.0);
  CHECK(box.south_west.lon() == -89.0);
  CHECK(box.north_east.lat() == 30.0);
  CHECK(box.north_east.lon() == -87.0);
}

TEST_CASE("a file without a mark has no box", "[view][marks]") {
  CHECK(view::summarize(view::MarkContent{
            .file = {}, .marks = {}, .unit = core::MarkUnit::foot}) ==
        view::MarkSummary{.marks = 0, .dry = 0, .bounds = std::nullopt});
}
