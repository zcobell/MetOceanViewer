// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// view::summarize (mov/view/project_summary.hpp): a project layer's station
// count, time span and bounds, from its table.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <string_view>
#include <utility>

#include "mov/core/time.hpp"
#include "mov/io/imeds.hpp"
#include "mov/view/project_summary.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace view = mov::view;
using namespace std::chrono_literals;

[[nodiscard]] core::StationTable table_of(std::string_view imeds) {
  auto parsed = io::parse_imeds(imeds, {});
  REQUIRE(parsed.has_value());
  return std::move(parsed->value.table);
}

}  // namespace

TEST_CASE("a project's summary spans every station", "[view][project]") {
  const core::StationTable table = table_of(
      "% IMEDS\n% x\nNOAA UTC MSL\n"
      "A 30.0 -88.0\n"
      "2015 07 01 00 00 00 1.0\n"
      "2015 07 02 00 00 00 1.0\n"
      "B 29.0 -87.0\n"
      "2015 06 30 12 00 00 1.0\n"
      "2015 07 01 06 00 00 1.0\n");
  const view::ProjectSummary summary = view::summarize(table);
  CHECK(summary.stations == 2);
  REQUIRE(summary.span.has_value());
  if (const auto& span = summary.span) {
    CHECK(span->first ==
          core::Time{std::chrono::sys_days{2015y / 6 / 30} + 12h});
    CHECK(span->last == core::Time{std::chrono::sys_days{2015y / 7 / 2}});
  }
  REQUIRE(summary.bounds.has_value());
  if (const auto& bounds = summary.bounds) {
    CHECK(bounds->south_west.lat() == 29.0);
    CHECK(bounds->south_west.lon() == -88.0);
    CHECK(bounds->north_east.lat() == 30.0);
    CHECK(bounds->north_east.lon() == -87.0);
  }
}

TEST_CASE("an empty project has no span and no bounds", "[view][project]") {
  const view::ProjectSummary summary = view::summarize(core::StationTable{});
  CHECK(summary == view::ProjectSummary{.stations = 0,
                                        .span = std::nullopt,
                                        .bounds = std::nullopt});
}
